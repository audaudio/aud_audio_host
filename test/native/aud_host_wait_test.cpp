// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_wait.hpp"

#include "aud_test.hpp"

using namespace aud_host;

namespace {
constexpr int64_t kBlock = 2'666'667;  // 128 frames at 48 kHz
constexpr int64_t kHalf = kBlock / 2;
}  // namespace

AUD_TEST(one_node_may_wait_half_a_block) {
  WaitGroup group;
  WaitMember a;
  for (int i = 0; i < 3; ++i) {
    const int64_t now = 1000 + i * kBlock;
    AUD_CHECK(group.enter(a, i * 128, kBlock, now, true) == now + kHalf);
    WaitGroup::took(a, 100'000);
  }
}

AUD_TEST(the_limit_counts_from_the_first_node) {
  WaitGroup group;
  WaitMember a, b;
  AUD_CHECK(group.enter(a, 0, kBlock, 1000, true) == 1000 + kHalf);
  // The second one comes a millisecond later and gets no more time.
  AUD_CHECK(group.enter(b, 0, kBlock, 1'001'000, true) == 1000 + kHalf);
}

AUD_TEST(a_node_leaves_the_ones_behind_it_their_time) {
  WaitGroup group;
  WaitMember a, b, c;
  a.needNs = b.needNs = c.needNs = 100'000;
  group.enter(a, 0, kBlock, 0, true);
  group.enter(b, 0, kBlock, 0, true);
  group.enter(c, 0, kBlock, 0, true);
  const int64_t margin = kBlock / WaitGroup::kMarginPart;
  AUD_CHECK(group.enter(a, 128, kBlock, 0, true) ==
            kHalf - 2 * 200'000 - margin);
  // a hung until its deadline, b hangs as well: c still has its share.
  const int64_t later = kHalf - 2 * 200'000 - margin;
  // Not enough is left for twice the need and the margin: half and half.
  const int64_t last = kHalf - (kHalf - later) / 2;
  AUD_CHECK(group.enter(b, 128, kBlock, later, true) == last);
  AUD_CHECK(group.enter(c, 128, kBlock, last, true) == kHalf);
  AUD_CHECK(kHalf - last > 2 * 100'000);
}

AUD_TEST(greedy_nodes_leave_a_fair_part) {
  WaitGroup group;
  WaitMember a, b;
  a.needNs = 10'000;
  b.needNs = 50'000'000;
  group.enter(a, 0, kBlock, 0, true);
  group.enter(b, 0, kBlock, 0, true);
  AUD_CHECK(group.enter(a, 128, kBlock, 0, true) == kHalf - kHalf / 2);
}

AUD_TEST(a_node_that_does_not_ask_takes_no_part) {
  WaitGroup group;
  WaitMember a, b;
  b.needNs = 500'000;
  group.enter(a, 0, kBlock, 0, true);
  group.enter(b, 0, kBlock, 0, false);
  AUD_CHECK(group.enter(a, 128, kBlock, 0, true) == kHalf);
}

AUD_TEST(the_same_position_again_is_a_new_block) {
  WaitGroup group;
  WaitMember a;
  group.enter(a, 0, kBlock, 0, true);
  AUD_CHECK(group.enter(a, 0, kBlock, 9'000'000, true) == 9'000'000 + kHalf);
}

AUD_TEST(the_need_follows_peaks_and_forgets_them) {
  WaitMember a;
  WaitGroup::took(a, 640'000);
  AUD_CHECK(a.needNs == 640'000);
  WaitGroup::took(a, 1000);
  AUD_CHECK(a.needNs == 630'000);
  for (int i = 0; i < 1000; ++i) WaitGroup::took(a, 1000);
  AUD_CHECK(a.needNs < 2000);
}
