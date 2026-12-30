// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The helper that opens a VST3 module to read what is in it. A module runs code
// of its maker as soon as it is loaded; one that crashes or hangs then takes
// this process along and not the app.
//
//   aud_host_scan.exe <library> <result file>
//
// Ends with 0 when the result is written, with 1 when the library is no
// module that loads here.

#include "aud_host_scan.hpp"
#include "aud_host_text.hpp"
#include "aud_host_windows.hpp"

#include <ole2.h>

using namespace aud_host;

namespace {

// Ends at once: the threads and the clean-up of a module may hang.
[[noreturn]] void end(UINT code) {
  TerminateProcess(GetCurrentProcess(), code);
  ExitProcess(code);
}

}  // namespace

int wmain(int count, wchar_t** arguments) {
  if (count != 3) return 2;
  // A crash says nothing on the screen.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
               SEM_NOOPENFILEERRORBOX);
  OleInitialize(nullptr);
  std::string error;
  Steinberg::IPluginFactory* factory = loadModule(arguments[1], &error);
  if (factory == nullptr) end(1);
  std::vector<std::string> lines;
  for (const PluginClass& found : instrumentsOf(factory)) {
    lines.push_back(classLine(found));
  }
  lines.emplace_back(kScanEnd);
  end(writeLines(arguments[2], lines) ? 0 : 2);
}
