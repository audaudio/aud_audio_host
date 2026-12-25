// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// How long the plugins of one graph may hold its audio thread. A graph calls
// its nodes one after the other; if each hosting node waited half a block for
// itself, two plugins that hang in the same block would take all of it. So
// there is one limit for all of them: half a block, counted from the first
// hosting node of the block.
//
// The first node must not use it up either, or a plugin that hangs would
// silence the healthy ones behind it. So a node leaves the ones behind it
// twice the time they needed lately, and a margin for a wait that ends a
// little after its limit. All of it is plain arithmetic on the
// audio thread of the graph; nothing here waits, locks or allocates.

#ifndef AUD_HOST_WAIT_HPP
#define AUD_HOST_WAIT_HPP

#include <algorithm>
#include <cstdint>

namespace aud_host {

// What a hosting node keeps between the blocks for WaitGroup.
struct WaitMember {
  uint64_t block = 0;   // the last block the node took part in
  int64_t needNs = 0;   // how long its plugin takes, the peaks weigh more
};

// The hosting nodes of one graph. [realtime] throughout, one thread at a
// time.
class WaitGroup {
 public:
  // The part of a block all plugins together may hold up.
  static constexpr double kShare = 0.5;
  // The margin: a part of the block, and what it is at least.
  static constexpr int64_t kMarginPart = 16;
  static constexpr int64_t kMinMarginNs = 60000;

  // Enters the node into the block at `position` that lasts `blockNs`;
  // returns the time by which its plugin has to be done. `asks` is whether
  // the node waits for its plugin at all.
  int64_t enter(WaitMember& member, int64_t position, int64_t blockNs,
                int64_t nowNs, bool asks) {
    // The same position again is a new block when the node was in the last
    // one: a render that starts over.
    if (block_ == 0 || position != position_ || member.block == block_) {
      ++block_;
      position_ = position;
      deadlineNs_ = nowNs + static_cast<int64_t>(blockNs * kShare);
      lastNodes_ = nodes_;
      lastNeedNs_ = needNs_;
      nodes_ = 0;
      needNs_ = 0;
    }
    member.block = block_;
    if (!asks) return nowNs;
    nodes_ += 1;
    needNs_ += member.needNs;
    const int64_t behind = std::max<int64_t>(0, int64_t(lastNodes_) - nodes_);
    if (behind == 0) return deadlineNs_;
    const int64_t left = std::max<int64_t>(0, deadlineNs_ - nowNs);
    const int64_t need = std::max<int64_t>(0, lastNeedNs_ - needNs_);
    // Never more than a fair part, so that greedy nodes behind this one do
    // not take its own time.
    const int64_t margin = std::max(kMinMarginNs, blockNs / kMarginPart);
    const int64_t kept = std::min(2 * need + margin,
                                  left * behind / (behind + 1));
    return deadlineNs_ - kept;
  }

  // The plugin of the node came back after `tookNs`.
  static void took(WaitMember& member, int64_t tookNs) {
    member.needNs = std::max(tookNs, member.needNs - member.needNs / 64);
  }

 private:
  uint64_t block_ = 0;
  int64_t position_ = 0;
  int64_t deadlineNs_ = 0;
  uint32_t nodes_ = 0;
  uint32_t lastNodes_ = 0;
  int64_t needNs_ = 0;
  int64_t lastNeedNs_ = 0;
};

}  // namespace aud_host

#endif  // AUD_HOST_WAIT_HPP
