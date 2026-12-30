// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_module_reader.hpp"

#include <mutex>

#include "aud_host_core.hpp"
#include "aud_host_scan.hpp"
#include "aud_host_text.hpp"
#include "aud_host_windows.hpp"

namespace fs = std::filesystem;

namespace aud_host {

namespace {

// The helper lies next to the library this code is in.
fs::path helperPath() {
  static const char kHere = 0;
  HMODULE own = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     reinterpret_cast<const wchar_t*>(&kHere), &own);
  std::wstring path(32768, L'\0');
  path.resize(GetModuleFileNameW(own, path.data(),
                                 static_cast<DWORD>(path.size())));
  return fs::path(path).parent_path() / L"aud_host_scan.exe";
}

fs::path resultPath() {
  static std::atomic<uint32_t> count{0};
  std::error_code error;
  return fs::temp_directory_path(error) /
         ("aud_host_scan_" + std::to_string(GetCurrentProcessId()) + "_" +
          std::to_string(count.fetch_add(1)) + ".txt");
}

HANDLE createJob() {
  const HANDLE job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags =
      JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
      JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
  SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits,
                          sizeof(limits));
  return job;
}

}  // namespace

std::unique_ptr<ModuleReader> ModuleReader::start(const fs::path& library) {
  static const fs::path helper = helperPath();
  std::unique_ptr<ModuleReader> reader(new ModuleReader());
  reader->file_ = resultPath();
  std::wstring command = L"\"" + helper.native() + L"\" \"" +
                         library.native() + L"\" \"" +
                         reader->file_.native() + L"\"";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE,
                      CREATE_SUSPENDED | CREATE_NO_WINDOW |
                          BELOW_NORMAL_PRIORITY_CLASS,
                      nullptr, nullptr, &startup, &process)) {
    static std::once_flag once;
    std::call_once(once, [] {
      note("no plugin is listed, because " + utf8(helper.native()) +
           " does not start");
    });
    return nullptr;
  }
  reader->process_ = process.hProcess;
  reader->startedAt_ = nowNs();
  reader->job_ = createJob();
  AssignProcessToJobObject(reader->job_, process.hProcess);
  ResumeThread(process.hThread);
  CloseHandle(process.hThread);
  return reader;
}

ModuleReader::~ModuleReader() {
  if (process_ == nullptr) return;
  // The process by itself as well: it is in no job if Windows refused that.
  TerminateProcess(process_, 1);
  CloseHandle(job_);
  WaitForSingleObject(process_, 1000);
  CloseHandle(process_);
  std::error_code error;
  fs::remove(file_, error);
}

uint32_t ModuleReader::code() const {
  DWORD code = 1;
  GetExitCodeProcess(process_, &code);
  return code;
}

std::optional<std::vector<PluginClass>> ModuleReader::result() const {
  const auto lines = readLines(file_);
  if (code() != 0 || lines.empty() || lines.back() != kScanEnd) {
    return std::nullopt;
  }
  std::vector<PluginClass> plugins;
  for (const std::string& line : lines) {
    if (auto found = classOf(line)) plugins.push_back(*found);
  }
  return plugins;
}

}  // namespace aud_host
