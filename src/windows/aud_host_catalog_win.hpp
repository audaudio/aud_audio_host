// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The installed VST3 instruments. Windows has no registry of them, so a thread
// looks through the folders of VST3 and lets a helper process open each module
// that is new (aud_host_scan_main.cpp). What it found is kept in a file by the
// path, the size and the date of the module, also that a module cannot be read:
// one that crashes the helper is not tried again until it changes.

#ifndef AUD_HOST_CATALOG_WIN_HPP
#define AUD_HOST_CATALOG_WIN_HPP

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "aud_host_module.hpp"

namespace aud_host {

struct Installed {
  PluginClass plugin;
  std::filesystem::path library;
  bool operator==(const Installed&) const = default;
};

// What the catalog tells.
enum class CatalogNews {
  // A first look, or one that was asked for, is through.
  ready,
  changed,
};

// How many modules are read at once, how long one may take, and how long the
// list waits for all of them. Replaced by tests.
constexpr size_t kReaders = 4;
extern std::atomic<int64_t> readNs;
extern std::atomic<int64_t> patienceNs;

class Catalog {
 public:
  struct Places {
    std::vector<std::filesystem::path> folders;
    // The file that keeps what was found; none keeps nothing.
    std::filesystem::path cache;
  };
  using Found = std::function<void(std::optional<Installed>)>;

  // The one of the process; its thread starts with the first question.
  static Catalog& get();

  // Looks elsewhere from now on; null goes back to the places of the system.
  void setPlaces(std::optional<Places> places);
  // Looks again, beyond what the folders tell by themselves.
  void look();
  // Whether list() has everything. False until the first look is through; a
  // module that takes long does not hold it up.
  bool ready();
  std::vector<Installed> list();
  // Tells where a plugin is, as soon as that is known; none when it is not
  // installed. Called on the thread of the catalog.
  void find(const std::string& id, Found found);
  // Hears the news on the thread of the catalog; null ends it.
  void listen(std::function<void(CatalogNews)> listener);

 private:
  // A module file, and what was read of it.
  struct Module {
    std::filesystem::path library;
    std::string stamp;  // the size and the date
    bool readable = false;
    std::vector<PluginClass> plugins;
  };
  // What a look is for: the questions and the places it has to answer.
  struct Look {
    Places places;
    uint64_t round = 0;
    uint64_t move = 0;
  };

  Catalog();
  void start();
  void run();
  Look nextLook();
  void lookThrough(const Look& look);
  std::vector<Module> modulesIn(const Look& look);
  void read(const Look& look, std::vector<Module>* modules);
  bool moved(const Look& look);
  void readCache(const std::filesystem::path& file);
  void writeCache(const std::filesystem::path& file);
  // Makes the list known and answers who waits for a plugin; `through` when
  // nothing is left to read.
  void publish(const Look& look, const std::vector<Module>& modules,
               bool ready, bool through);

  void* const wake_;
  std::mutex mutex_;
  bool started_ = false;
  std::optional<Places> places_;
  uint64_t round_ = 1;  // counts the looks that were asked for
  uint64_t move_ = 1;   // counts the changes of the places
  bool ready_ = false;
  bool everReady_ = false;  // since the places changed
  std::vector<Installed> list_;
  std::vector<std::pair<std::string, Found>> waiting_;

  // Of the thread alone: the modules that were read, by their paths.
  std::map<std::filesystem::path, Module> known_;
  uint64_t knownMove_ = 0;

  std::mutex listenerMutex_;
  std::function<void(CatalogNews)> listener_;
};

}  // namespace aud_host

#endif  // AUD_HOST_CATALOG_WIN_HPP
