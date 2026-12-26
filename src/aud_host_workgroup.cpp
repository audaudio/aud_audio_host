// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_workgroup.hpp"

#include <TargetConditionals.h>
#include <os/object.h>

#include <mutex>

#if TARGET_OS_OSX
#include <CoreAudio/CoreAudio.h>
#include <dispatch/dispatch.h>
#endif

namespace aud_host {

std::atomic<uint64_t> workgroupVersion{1};

namespace {

std::mutex mutex;
os_workgroup_t chosen = nullptr;  // retained

#if TARGET_OS_OSX
AudioObjectPropertyAddress addressOf(AudioObjectPropertySelector selector) {
  return {selector, kAudioObjectPropertyScopeGlobal,
          kAudioObjectPropertyElementMain};
}

// The workgroup of the default output, retained, or null.
os_workgroup_t systemWorkgroup() {
  AudioObjectID device = kAudioObjectUnknown;
  UInt32 size = sizeof(device);
  auto address = addressOf(kAudioHardwarePropertyDefaultOutputDevice);
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr,
                                 &size, &device) != noErr) {
    return nullptr;
  }
  address = addressOf(kAudioDevicePropertyIOThreadOSWorkgroup);
  os_workgroup_t group = nullptr;
  size = sizeof(group);
  if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &group) !=
      noErr) {
    return nullptr;
  }
  return group;
}

// Another default output has another workgroup.
void watchSystem() {
  static std::once_flag once;
  std::call_once(once, [] {
    auto address = addressOf(kAudioHardwarePropertyDefaultOutputDevice);
    AudioObjectAddPropertyListenerBlock(
        kAudioObjectSystemObject, &address,
        dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),
        ^(UInt32, const AudioObjectPropertyAddress*) {
          workgroupVersion.fetch_add(1);
        });
  });
}
#else
os_workgroup_t systemWorkgroup() { return nullptr; }
void watchSystem() {}
#endif

// The workgroup to join, retained, or null.
os_workgroup_t currentWorkgroup() {
  watchSystem();
  std::lock_guard<std::mutex> lock(mutex);
  if (chosen != nullptr) {
    return static_cast<os_workgroup_t>(os_retain(chosen));
  }
  return systemWorkgroup();
}

}  // namespace

void setWorkgroup(void* workgroup) {
  auto* group = static_cast<os_workgroup_t>(workgroup);
  if (group != nullptr) os_retain(group);
  {
    std::lock_guard<std::mutex> lock(mutex);
    std::swap(chosen, group);
  }
  if (group != nullptr) os_release(group);
  workgroupVersion.fetch_add(1);
}

void WorkgroupMember::follow() {
  const uint64_t version = workgroupVersion.load(std::memory_order_acquire);
  if (version == version_) return;
  version_ = version;
  leave();
  os_workgroup_t group = currentWorkgroup();
  if (group == nullptr) return;
  if (os_workgroup_join(group, &token_) == 0) {
    group_ = group;
  } else {
    os_release(group);
  }
}

void WorkgroupMember::leave() {
  if (group_ == nullptr) return;
  auto* group = static_cast<os_workgroup_t>(group_);
  os_workgroup_leave(group, &token_);
  os_release(group);
  group_ = nullptr;
}

}  // namespace aud_host
