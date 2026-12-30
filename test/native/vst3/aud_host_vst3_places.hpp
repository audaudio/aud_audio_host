// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The folders of the tests: the modules of test/vst3 and a place to write to.
// No test may look into the folders of the system, where plugins of others lie.

#ifndef AUD_HOST_VST3_PLACES_HPP
#define AUD_HOST_VST3_PLACES_HPP

#include <cstdlib>
#include <filesystem>
#include <string>

#include "aud_host_catalog_win.hpp"

namespace aud_test {

namespace fs = std::filesystem;

inline const char* const kUnitId = "41554454455354310000000000000001";
inline const char* const kMonoId = "41554454455354310000000000000003";

// How long the list waits for all modules in a test.
constexpr int64_t kPatienceNs = 60'000'000'000;

// The folder scripts/test-vst3.js built.
inline fs::path modules() { return _wgetenv(L"AUD_TEST_VST3"); }

// An empty folder of its own for a test, gone at its end.
class Scratch {
 public:
  explicit Scratch(const std::string& name)
      : path_(fs::temp_directory_path() / ("aud_host_test_" + name)) {
    clear();
    fs::create_directories(path_);
  }
  ~Scratch() { clear(); }
  const fs::path& path() const { return path_; }

 private:
  void clear() {
    std::error_code error;
    fs::remove_all(path_, error);
  }
  const fs::path path_;
};

// Lets the catalog look at the modules that work, and nowhere else.
inline void useGoodModules() {
  aud_host::Catalog::get().setPlaces(
      aud_host::Catalog::Places{{modules() / "good"}, {}});
}

}  // namespace aud_test

#endif  // AUD_HOST_VST3_PLACES_HPP
