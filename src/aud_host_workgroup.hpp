// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The workgroup of the audio device: the threads of the plugins join it, so
// that the system runs them together with the audio thread, by the same
// deadline. Without it a block with several plugins takes up to twice as
// long.

#ifndef AUD_HOST_WORKGROUP_HPP
#define AUD_HOST_WORKGROUP_HPP

#include <os/workgroup.h>

#include <atomic>
#include <cstdint>

namespace aud_host {

// Counts the changes of the workgroup, so that a thread notices one without
// a lock.
extern std::atomic<uint64_t> workgroupVersion;

// Sets the workgroup of the device that plays, an os_workgroup_t, or null to
// go back to what the system tells: on a Mac the one of its default output,
// elsewhere none. [control]
void setWorkgroup(void* workgroup);

// The membership of one thread. Used by that thread alone.
class WorkgroupMember {
 public:
  ~WorkgroupMember() { leave(); }
  // Follows the workgroup of the device; cheap while it stays the same.
  void follow();
  void leave();
  bool joined() const { return group_ != nullptr; }

 private:
  uint64_t version_ = 0;
  void* group_ = nullptr;
  os_workgroup_join_token_s token_{};
};

}  // namespace aud_host

#endif  // AUD_HOST_WORKGROUP_HPP
