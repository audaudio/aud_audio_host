// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_vst3_places.hpp"
#include "aud_test.hpp"

int main() {
  // Windows holds a program that it has never seen for up to 10 seconds when
  // it starts, and the helper was built a moment ago.
  aud_host::patienceNs = aud_test::kPatienceNs;
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  aud_test::useGoodModules();
  return aud_test::run();
}
