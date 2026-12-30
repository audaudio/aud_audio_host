// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// What a core needs of Windows: the clock, a semaphore whose wait ends at a
// time and the class of its thread.

#define _CRT_RAND_S  // rand_s(), a number nobody can guess

#include "aud_host_windows.hpp"

#include <avrt.h>
#include <stdlib.h>
#if defined(_M_X64)
#include <immintrin.h>
#endif

#include "aud_host_core.hpp"
#include "aud_host_workgroup.hpp"

namespace aud_host {

namespace {

int64_t frequency() {
  LARGE_INTEGER value;
  QueryPerformanceFrequency(&value);
  return value.QuadPart;
}

constexpr int64_t kLookNs = 700'000;

}  // namespace

int64_t nowNs() {
  static const int64_t kFrequency = frequency();
  LARGE_INTEGER count;
  QueryPerformanceCounter(&count);
  // In two parts, so that nothing runs over.
  return count.QuadPart / kFrequency * 1'000'000'000 +
         count.QuadPart % kFrequency * 1'000'000'000 / kFrequency;
}

// ############################################################################

Semaphore::Semaphore()
    : handle_(CreateSemaphoreExW(nullptr, 0, LONG_MAX, nullptr, 0,
                                 SEMAPHORE_ALL_ACCESS)),
      timer_(CreateWaitableTimerExW(nullptr, nullptr,
                                    CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                    TIMER_ALL_ACCESS)) {
  // Before Windows 10 1803 there is none of high resolution.
  if (timer_ == nullptr) {
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
  }
}

Semaphore::~Semaphore() {
  CloseHandle(handle_);
  if (timer_ != nullptr) CloseHandle(timer_);
}

void Semaphore::post() { ReleaseSemaphore(handle_, 1, nullptr); }

void Semaphore::wait() { WaitForSingleObject(handle_, INFINITE); }

// The limit of a wait counts in milliseconds and in ticks of the system, which
// may last 15 of them. A timer is exact to half a millisecond, which is more
// than a node behind this one may have left. So the thread looks by itself for
// the last part, which it only gets to when a plugin is late.
void Semaphore::waitUntil(int64_t timeNs) {
  const int64_t left = timeNs - nowNs() - kLookNs;
  LARGE_INTEGER due;
  due.QuadPart = -left / 100;  // from now on, in 100 ns
  if (left > 0 && timer_ != nullptr &&
      SetWaitableTimerEx(timer_, &due, 0, nullptr, nullptr, nullptr, 0)) {
    const HANDLE both[] = {handle_, timer_};
    if (WaitForMultipleObjects(2, both, FALSE,
                               static_cast<DWORD>(left / 1'000'000 + 20)) ==
        WAIT_OBJECT_0) {
      return;
    }
  }
  while (nowNs() < timeNs && WaitForSingleObject(handle_, 0) != WAIT_OBJECT_0) {
    YieldProcessor();
  }
}

// ############################################################################

Core::Core() {
  do {
    unsigned int high = 0;
    unsigned int low = 0;
    rand_s(&high);
    rand_s(&low);
    number_ = (uint64_t(high) << 32 | low) >> 1;  // fits a signed integer
  } while (number_ == 0);
}

// The class "Pro Audio" has no period; WorkgroupMember joins it.
void Core::followClock(uint32_t) {}

// ############################################################################

std::atomic<uint64_t> workgroupVersion{1};

void setWorkgroup(void*) {}

void WorkgroupMember::follow() {
  if (asked_) return;
  asked_ = true;
  SetThreadDescription(GetCurrentThread(), L"aud.host.plugin");
#if defined(_M_X64)
  // Numbers too small to be heard take many times as long: flush them to zero,
  // in results and in operands.
  _mm_setcsr(_mm_getcsr() | 0x8040);
#endif
  DWORD task = 0;
  group_ = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
}

void WorkgroupMember::leave() {
  if (group_ != nullptr) AvRevertMmThreadCharacteristics(group_);
  group_ = nullptr;
  asked_ = false;
}

}  // namespace aud_host
