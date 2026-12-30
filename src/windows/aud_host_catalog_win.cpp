// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_catalog_win.hpp"

#include <algorithm>
#include <list>
#include <thread>

#include "aud_host_core.hpp"
#include "aud_host_module_reader.hpp"
#include "aud_host_scan.hpp"
#include "aud_host_text.hpp"
#include "aud_host_windows.hpp"

#include <shlobj.h>

namespace fs = std::filesystem;

namespace aud_host {

std::atomic<int64_t> readNs{60'000'000'000};
std::atomic<int64_t> patienceNs{10'000'000'000};

namespace {

// The first line of the cache: another version of it is not read.
constexpr const char* kCacheHead = "aud_audio_host 1";

// How long the folders have to be quiet before a change counts: an installer
// writes many files. And how often a folder that is not there is looked for.
constexpr DWORD kSettleMs = 1000;
constexpr DWORD kMissingMs = 5000;

// A module that was just installed may fail once, while a virus scanner holds
// it. So one that fails is tried again after this time, before that is kept.
constexpr int64_t kAgainNs = 500'000'000;

// Folders in folders, at most this deep; a link may lead around in a circle.
constexpr int kDepth = 8;

fs::path knownFolder(const KNOWNFOLDERID& id) {
  wchar_t* path = nullptr;
  SHGetKnownFolderPath(id, 0, nullptr, &path);
  fs::path out = path == nullptr ? L"" : path;
  CoTaskMemFree(path);
  return out;
}

// The folders VST3 names, in its order: of the user, of the device, of the app.
Catalog::Places systemPlaces() {
  std::wstring app(32768, L'\0');
  app.resize(GetModuleFileNameW(nullptr, app.data(),
                                static_cast<DWORD>(app.size())));
  return {{knownFolder(FOLDERID_UserProgramFilesCommon) / L"VST3",
           knownFolder(FOLDERID_ProgramFilesCommon) / L"VST3",
           fs::path(app).parent_path() / L"VST3"},
          knownFolder(FOLDERID_LocalAppData) / L"aud_audio_host" /
              L"vst3.txt"};
}

bool isModule(const fs::path& path) {
  return CompareStringOrdinal(path.extension().c_str(), -1, L".vst3", -1,
                              TRUE) == CSTR_EQUAL;
}

// The libraries of the modules in a folder. What cannot be read is passed
// over: a dead link, a folder of somebody else.
void collect(const fs::path& folder, int depth, std::vector<fs::path>* out) {
  std::error_code error;
  fs::directory_iterator it(
      folder, fs::directory_options::skip_permission_denied, error);
  std::vector<fs::path> entries;
  for (; !error && it != fs::directory_iterator(); it.increment(error)) {
    entries.push_back(it->path());
  }
  std::sort(entries.begin(), entries.end());
  for (const fs::path& path : entries) {
    if (isModule(path)) {
      if (auto library = libraryOf(path)) out->push_back(*library);
    } else if (depth > 1 && fs::is_directory(path, error)) {
      collect(path, depth - 1, out);
    }
  }
}

// What changes when a file does.
std::string stampOf(const fs::path& file) {
  std::error_code error;
  const auto size = fs::file_size(file, error);
  const auto date = fs::last_write_time(file, error).time_since_epoch();
  return std::to_string(size) + ":" + std::to_string(date.count());
}

// ############################################################################
// Hears of changes in the folders. Of the thread alone.
class Watch {
 public:
  ~Watch() { clear(); }

  void follow(const std::vector<fs::path>& folders) {
    clear();
    folders_ = folders;
    retry();
  }

  // Waits for `wake`, for a change or for a folder that appeared.
  void wait(HANDLE wake) {
    while (true) {
      const size_t missing =
          size_t(std::count(handles_.begin(), handles_.end(), nullptr));
      std::vector<HANDLE> all = {wake};
      for (HANDLE handle : handles_) {
        if (handle != nullptr && all.size() < MAXIMUM_WAIT_OBJECTS) {
          all.push_back(handle);
        }
      }
      const DWORD at =
          WaitForMultipleObjects(static_cast<DWORD>(all.size()), all.data(),
                                 FALSE, missing > 0 ? kMissingMs : INFINITE);
      if (at == WAIT_OBJECT_0) return;
      if (at < WAIT_OBJECT_0 + all.size()) return settle(all, at);
      if (retry()) return;
    }
  }

 private:
  // Waits until nothing changed for a while.
  static void settle(const std::vector<HANDLE>& all, DWORD at) {
    while (at > WAIT_OBJECT_0 && at < WAIT_OBJECT_0 + all.size()) {
      if (!FindNextChangeNotification(all[at - WAIT_OBJECT_0])) return;
      at = WaitForMultipleObjects(static_cast<DWORD>(all.size()), all.data(),
                                  FALSE, kSettleMs);
    }
    // What was asked for meanwhile is answered by the look that follows.
  }

  // Follows the folders that are there by now; whether one is new.
  bool retry() {
    bool any = false;
    handles_.resize(folders_.size());
    for (size_t i = 0; i < folders_.size(); ++i) {
      if (handles_[i] != nullptr) continue;
      const HANDLE handle = FindFirstChangeNotificationW(
          folders_[i].c_str(), TRUE,
          FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
              FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
      if (handle == INVALID_HANDLE_VALUE) continue;
      handles_[i] = handle;
      any = true;
    }
    return any;
  }

  void clear() {
    for (HANDLE handle : handles_) {
      if (handle != nullptr) FindCloseChangeNotification(handle);
    }
    handles_.clear();
  }

  std::vector<fs::path> folders_;
  std::vector<HANDLE> handles_;
};

}  // namespace

// ############################################################################

Catalog& Catalog::get() {
  static auto* catalog = new Catalog();
  return *catalog;
}

Catalog::Catalog() : wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}

// Under mutex_.
void Catalog::start() {
  if (started_) return;
  started_ = true;
  std::thread([this] { run(); }).detach();
}

void Catalog::setPlaces(std::optional<Places> places) {
  std::lock_guard<std::mutex> lock(mutex_);
  places_ = std::move(places);
  list_.clear();
  ready_ = everReady_ = false;
  round_ += 1;
  move_ += 1;
  SetEvent(wake_);
}

void Catalog::look() {
  std::lock_guard<std::mutex> lock(mutex_);
  start();
  ready_ = false;
  round_ += 1;
  SetEvent(wake_);
}

bool Catalog::ready() {
  std::lock_guard<std::mutex> lock(mutex_);
  start();
  return ready_;
}

std::vector<Installed> Catalog::list() {
  std::lock_guard<std::mutex> lock(mutex_);
  return list_;
}

void Catalog::find(const std::string& id, Found found) {
  std::lock_guard<std::mutex> lock(mutex_);
  start();
  waiting_.emplace_back(id, std::move(found));
  SetEvent(wake_);
}

void Catalog::listen(std::function<void(CatalogNews)> listener) {
  std::lock_guard<std::mutex> lock(listenerMutex_);
  listener_ = std::move(listener);
}

// ############################################################################
// The thread

void Catalog::run() {
  SetThreadDescription(GetCurrentThread(), L"aud.host.catalog");
  Watch watch;
  uint64_t watched = 0;
  while (true) {
    const Look look = nextLook();
    // The watch first: what changes during the look is seen by the next one.
    if (look.move != watched) watch.follow(look.places.folders);
    watched = look.move;
    lookThrough(look);
    if (!moved(look)) watch.wait(wake_);
  }
}

Catalog::Look Catalog::nextLook() {
  std::lock_guard<std::mutex> lock(mutex_);
  return {places_ ? *places_ : systemPlaces(), round_, move_};
}

bool Catalog::moved(const Look& look) {
  std::lock_guard<std::mutex> lock(mutex_);
  return move_ != look.move;
}

void Catalog::lookThrough(const Look& look) {
  if (look.move != knownMove_) readCache(look.places.cache);
  knownMove_ = look.move;
  std::vector<Module> modules = modulesIn(look);
  read(look, &modules);
  if (moved(look)) return;
  publish(look, modules, true, true);
}

// The modules that are there, with what is known of them.
std::vector<Catalog::Module> Catalog::modulesIn(const Look& look) {
  std::vector<fs::path> libraries;
  for (const fs::path& folder : look.places.folders) {
    collect(folder, kDepth, &libraries);
  }
  std::vector<Module> modules;
  for (const fs::path& library : libraries) {
    Module module{library, stampOf(library), false, {}};
    const auto it = known_.find(library);
    if (it != known_.end() && it->second.stamp == module.stamp) {
      module = it->second;
    }
    modules.push_back(module);
  }
  return modules;
}

// Reads the modules nothing is known of, a few at a time.
void Catalog::read(const Look& look, std::vector<Module>* modules) {
  struct Job {
    Module* module = nullptr;
    int64_t from = 0;  // when it may start
    bool again = false;
    std::unique_ptr<ModuleReader> reader;
  };
  std::list<Job> jobs;
  for (Module& module : *modules) {
    const auto it = known_.find(module.library);
    if (it == known_.end() || it->second.stamp != module.stamp) {
      jobs.push_back({&module, 0, false, nullptr});
    }
  }
  if (jobs.empty()) return;
  const int64_t begin = nowNs();
  while (!jobs.empty()) {
    if (moved(look)) return;
    publish(look, *modules, nowNs() - begin > patienceNs, false);
    std::vector<HANDLE> running;
    for (Job& job : jobs) {
      if (job.reader == nullptr) {
        if (running.size() == kReaders || nowNs() < job.from) continue;
        job.reader = ModuleReader::start(job.module->library);
        // Without the helper nothing is known, and nothing is kept.
        if (job.reader == nullptr) return;
      }
      running.push_back(job.reader->process());
    }
    if (running.empty()) {
      Sleep(50);
    } else {
      WaitForMultipleObjects(static_cast<DWORD>(running.size()),
                             running.data(), FALSE, 100);
    }
    jobs.remove_if([this](Job& job) {
      if (job.reader == nullptr) return false;
      const bool ended =
          WaitForSingleObject(job.reader->process(), 0) == WAIT_OBJECT_0;
      if (!ended && nowNs() - job.reader->startedAt() < readNs) return false;
      const auto result = ended ? job.reader->result() : std::nullopt;
      const uint32_t code = job.reader->code();
      if (ended && !result && !job.again) {
        job = {job.module, nowNs() + kAgainNs, true, nullptr};
        return false;
      }
      job.module->readable = result.has_value();
      if (result) job.module->plugins = *result;
      if (!result) {
        note(utf8(job.module->library.native()) +
             " cannot be read and is left out until it changes; the helper " +
             (ended ? "ended with " + std::to_string(code) : "hangs"));
      }
      known_[job.module->library] = *job.module;
      return true;
    });
  }
  writeCache(look.places.cache);
}

// ............................................................................
// The cache: a line per module, followed by those of its plugins

void Catalog::readCache(const fs::path& file) {
  known_.clear();
  const auto lines = readLines(file);
  if (lines.empty() || lines.front() != kCacheHead) return;
  Module* module = nullptr;
  for (const std::string& line : lines) {
    const auto fields = splitFields(line);
    if (fields.size() == 4 && fields[0] == "module") {
      const fs::path library = wide(fields[1]);
      module = &known_[library];
      *module = {library, fields[2], fields[3] == "readable", {}};
    } else if (auto found = classOf(line); found && module != nullptr) {
      module->plugins.push_back(*found);
    }
  }
}

// Replaces the file as a whole: another app may read it right now.
void Catalog::writeCache(const fs::path& file) {
  if (file.empty()) return;
  std::vector<std::string> lines = {kCacheHead};
  std::error_code error;
  for (const auto& [library, module] : known_) {
    if (!fs::exists(library, error)) continue;
    lines.push_back(
        joinFields({"module", utf8(library.native()), module.stamp,
                    module.readable ? "readable" : "unreadable"}));
    for (const PluginClass& plugin : module.plugins) {
      lines.push_back(classLine(plugin));
    }
  }
  fs::create_directories(file.parent_path(), error);
  fs::path part = file;
  part += L"." + std::to_wstring(GetCurrentProcessId());
  if (!writeLines(part, lines) ||
      !MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    fs::remove(part, error);
  }
}

// ............................................................................

void Catalog::publish(const Look& look, const std::vector<Module>& modules,
                      bool ready, bool through) {
  std::vector<Installed> list;
  for (const Module& module : modules) {
    for (const PluginClass& plugin : module.plugins) {
      // The folder that comes first counts.
      const bool known =
          std::any_of(list.begin(), list.end(), [&](const Installed& other) {
            return other.plugin.id == plugin.id;
          });
      if (!known) list.push_back({plugin, module.library});
    }
  }
  std::vector<std::pair<Found, std::optional<Installed>>> answers;
  bool changed = false;
  bool gotReady = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (move_ != look.move) return;
    std::erase_if(waiting_, [&](auto& waiting) {
      const auto it =
          std::find_if(list.begin(), list.end(), [&](const Installed& other) {
            return other.plugin.id == waiting.first;
          });
      if (it == list.end() && !through) return false;
      answers.emplace_back(std::move(waiting.second),
                           it == list.end() ? std::nullopt
                                            : std::optional(*it));
      return true;
    });
    changed = everReady_ && list != list_;
    list_ = std::move(list);
    gotReady = ready && !ready_ && round_ == look.round;
    if (gotReady) ready_ = everReady_ = true;
  }
  for (auto& [found, where] : answers) found(where);
  std::lock_guard<std::mutex> lock(listenerMutex_);
  if (listener_ == nullptr) return;
  if (gotReady) listener_(CatalogNews::ready);
  if (changed) listener_(CatalogNews::changed);
}

}  // namespace aud_host
