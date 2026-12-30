// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A unit without a plugin, for the tests of the core and the node: it answers
// with a constant while a note sounds, takes as long as a test wants, sleeps
// or ends on demand and writes down what it was told.

#ifndef AUD_HOST_FAKE_UNIT_HPP
#define AUD_HOST_FAKE_UNIT_HPP

#if defined(_WIN32)
// clang-format off
#include "aud_host_windows.hpp"
#include <avrt.h>
// clang-format on
#else
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

#include "aud_host_core.hpp"

#if defined(_WIN32)
inline void usleep(uint32_t microseconds) {
  std::this_thread::sleep_for(std::chrono::microseconds(microseconds));
}
#endif

namespace aud_host {

struct FakeUnit : Unit {
  std::atomic<float> level{0.5f};
  std::atomic<int64_t> spinNs{0};    // of every block
  std::atomic<int64_t> sleepNs{0};   // of the next block only
  std::atomic<Rendered> answer{Rendered::ok};
  std::atomic<bool> there{true};
  std::atomic<int> renders{0};
  std::atomic<int> pings{0};
  std::mutex mutex;
  std::vector<Midi> heard;

  Rendered render(const Midi* midi, uint32_t count, uint32_t frames,
                  float* left, float* right) override {
    {
      std::lock_guard<std::mutex> lock(mutex);
      heard.insert(heard.end(), midi, midi + count);
    }
    const int64_t end = nowNs() + spinNs.load();
    while (nowNs() < end) {
    }
    const int64_t sleep = sleepNs.exchange(0);
    if (sleep > 0) usleep(static_cast<uint32_t>(sleep / 1000));
    for (uint32_t i = 0; i < frames; ++i) left[i] = right[i] = level.load();
    renders.fetch_add(1);
    return answer.load();
  }

  bool alive() override {
    pings.fetch_add(1);
    return there.load();
  }

  std::vector<Midi> take() {
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<Midi> all;
    all.swap(heard);
    return all;
  }
};

// Waits until `done` says yes, at most `seconds`.
template <typename Done>
bool eventually(Done done, double seconds = 3) {
  const int64_t end = nowNs() + static_cast<int64_t>(seconds * 1e9);
  while (!done()) {
    if (nowNs() > end) return false;
    usleep(1000);
  }
  return true;
}

// Runs `body` on a thread like the one a device calls for blocks of
// `blockNs`; an ordinary thread wakes up too late to judge a wait.
template <typename Body>
void onAudioThread(int64_t blockNs, Body body) {
  std::thread([&] {
#if defined(_WIN32)
    DWORD task = 0;
    AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
#else
    mach_timebase_info_data_t t;
    mach_timebase_info(&t);
    const auto ticks = static_cast<uint32_t>(blockNs * t.denom / t.numer);
    thread_time_constraint_policy_data_t policy{ticks, ticks / 2, ticks, 1};
    thread_policy_set(pthread_mach_thread_np(pthread_self()),
                      THREAD_TIME_CONSTRAINT_POLICY,
                      reinterpret_cast<thread_policy_t>(&policy),
                      THREAD_TIME_CONSTRAINT_POLICY_COUNT);
#endif
    body();
  }).join();
}

}  // namespace aud_host

#endif  // AUD_HOST_FAKE_UNIT_HPP
