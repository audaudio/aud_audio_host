// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// VST3 modules that do to the scan what a broken one does: with
// AUD_TEST_CRASH it runs into a null pointer, otherwise it never comes back.

#include "aud_host_windows.hpp"

extern "C" __declspec(dllexport) void* GetPluginFactory() {
#if defined(AUD_TEST_CRASH)
  RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0,
                 nullptr);
#else
  Sleep(INFINITE);
#endif
  return nullptr;
}
