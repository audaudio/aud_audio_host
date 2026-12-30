// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_vst3_state.hpp"

#include <cstdint>
#include <cstring>
#include <random>

#include "aud_test.hpp"

using namespace aud_host;
using namespace Steinberg;

namespace {
const std::string kId = "0123456789ABCDEF0123456789ABCDEF";
}

AUD_TEST(a_state_survives_its_bytes) {
  for (const Vst3State& state :
       {Vst3State{"component", "controller"}, Vst3State{"", ""},
        Vst3State{std::string(3, '\0'), ""}}) {
    const std::string bytes = packState(kId, state);
    AUD_CHECK(bytes.starts_with("VST3") && bytes.substr(8, 32) == kId);
    const auto back = unpackState(kId, bytes);
    AUD_CHECK(back && back->component == state.component);
    AUD_CHECK(back && back->controller == state.controller);
    AUD_CHECK(!unpackState("F" + kId.substr(1), bytes));
  }
}

AUD_TEST(bytes_that_are_no_state_are_refused) {
  const std::string bytes = packState(kId, {"component", "controller"});
  for (size_t size = 0; size < bytes.size(); ++size) {
    AUD_CHECK(!unpackState(kId, bytes.substr(0, size)));
  }
  // Every number of the file, larger than all of it.
  const size_t list = bytes.rfind("List");
  for (const size_t at : {size_t(40), list + 4, list + 12, list + 20,
                          list + 32, list + 40}) {
    for (const int64_t wrong : {int64_t(-1), INT64_MIN, INT64_MAX,
                                int64_t(bytes.size())}) {
      std::string broken = bytes;
      std::memcpy(broken.data() + at, &wrong, at == list + 4 ? 4 : 8);
      AUD_CHECK(!unpackState(kId, broken));
    }
  }
  // A controller alone is none.
  std::string alone = bytes;
  alone.replace(list + 8, 4, "Xomp");
  AUD_CHECK(!unpackState(kId, alone));
  // Whatever stands there, nothing outside of it is read.
  std::mt19937 random(1);
  for (int i = 0; i < 20000; ++i) {
    std::string broken = bytes;
    for (int k = 0; k < 3; ++k) {
      broken[random() % broken.size()] = char(random());
    }
    (void)unpackState(kId, broken);
  }
}

AUD_TEST(a_stream_stays_within_its_bytes) {
  auto stream = owned(new StateStream("abcdef"));
  char out[8] = {};
  int32 got = -1;
  int64 at = -1;
  AUD_CHECK(stream->read(out, 4, &got) == kResultOk && got == 4);
  AUD_CHECK(stream->read(out, 8, &got) == kResultOk && got == 2);
  AUD_CHECK(stream->read(out, 8, &got) == kResultOk && got == 0);
  AUD_CHECK(stream->read(out, -1, nullptr) == kResultOk);
  AUD_CHECK(stream->seek(-2, IBStream::kIBSeekEnd, &at) == kResultOk);
  AUD_CHECK(at == 4);
  AUD_CHECK(stream->seek(1, IBStream::kIBSeekCur, nullptr) == kResultOk);
  AUD_CHECK(stream->tell(&at) == kResultOk && at == 5);
  for (const int64 wrong : {int64(-7), INT64_MIN, INT64_MAX}) {
    AUD_CHECK(stream->seek(wrong, IBStream::kIBSeekEnd, &at) != kResultOk);
  }
  // Behind the end nothing is read, and a write fills the gap.
  AUD_CHECK(stream->seek(8, IBStream::kIBSeekSet, &at) == kResultOk);
  AUD_CHECK(stream->read(out, 1, &got) == kResultOk && got == 0);
  char more[] = "xy";
  AUD_CHECK(stream->write(more, 2, &got) == kResultOk && got == 2);
  AUD_CHECK(stream->bytes() == std::string("abcdef\0\0xy", 10));
  AUD_CHECK(stream->write(more, -1, &got) != kResultOk && got == 0);
  AUD_CHECK(stream->seek(1 << 30, IBStream::kIBSeekSet, &at) == kResultOk);
  AUD_CHECK(stream->write(more, 1, &got) != kResultOk);
}
