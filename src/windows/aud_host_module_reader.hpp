// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A module that a helper process reads. The helper lives in a job, so that it
// and whatever it starts end with this process and at the end of their time.

#ifndef AUD_HOST_MODULE_READER_HPP
#define AUD_HOST_MODULE_READER_HPP

#include <memory>
#include <vector>

#include "aud_host_module.hpp"

namespace aud_host {

class ModuleReader {
 public:
  // Null when the helper cannot start; the reason is noted once.
  static std::unique_ptr<ModuleReader> start(
      const std::filesystem::path& library);
  // Ends the helper if it still runs.
  ~ModuleReader();

  // Signaled once the helper ended. A HANDLE.
  void* process() const { return process_; }
  int64_t startedAt() const { return startedAt_; }
  // What the helper found, after it ended; none when the module could not be
  // read.
  std::optional<std::vector<PluginClass>> result() const;
  // How the helper ended: 0, 1 when the library does not load, or the code of
  // a crash. 259 while it runs.
  uint32_t code() const;

 private:
  ModuleReader() = default;

  void* job_ = nullptr;
  void* process_ = nullptr;
  int64_t startedAt_ = 0;
  std::filesystem::path file_;
};

}  // namespace aud_host

#endif  // AUD_HOST_MODULE_READER_HPP
