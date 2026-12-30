// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_core.hpp"

#if !defined(_WIN32)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/semaphore.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <stdlib.h>
#endif

#include <algorithm>
#include <chrono>
#include <map>
#include <thread>

#include "aud_host_workgroup.hpp"

namespace aud_host {

namespace {

// The cores by their numbers. [control]
struct Registry {
  std::mutex mutex;
  std::map<uint64_t, std::weak_ptr<Core>> cores;
  static Registry& get() {
    static auto* registry = new Registry();
    return *registry;
  }
};

#if !defined(_WIN32)
mach_timebase_info_data_t timebase() {
  mach_timebase_info_data_t info;
  mach_timebase_info(&info);
  return info;
}

const mach_timebase_info_data_t kTimebase = timebase();
#endif

// The block that warms a unit up.
constexpr uint32_t kWarmUpFrames = 128;

// A unit that nobody renders is asked this often whether it is still there.
constexpr int64_t kPingNs = 400'000'000;

}  // namespace

// The clock, the semaphore and the number for Windows are in
// windows/aud_host_core_win.cpp.
#if !defined(_WIN32)
int64_t nowNs() {
  return static_cast<int64_t>(
      static_cast<__uint128_t>(mach_absolute_time()) * kTimebase.numer /
      kTimebase.denom);
}

// ############################################################################

Semaphore::Semaphore() {
  semaphore_create(mach_task_self(), &handle_, SYNC_POLICY_FIFO, 0);
}
Semaphore::~Semaphore() { semaphore_destroy(mach_task_self(), handle_); }
void Semaphore::post() { semaphore_signal(handle_); }
void Semaphore::wait() {
  while (semaphore_wait(handle_) == KERN_ABORTED) {
  }
}
void Semaphore::waitUntil(int64_t timeNs) {
  const int64_t left = timeNs - nowNs();
  if (left <= 0) return;
  semaphore_timedwait(handle_,
                      {static_cast<unsigned>(left / 1'000'000'000),
                       static_cast<clock_res_t>(left % 1'000'000'000)});
}

// ############################################################################

Core::Core() {
  do {
    arc4random_buf(&number_, sizeof(number_));
    number_ >>= 1;  // fits a signed integer
  } while (number_ == 0);
}
#endif

std::shared_ptr<Core> Core::create() {
  std::shared_ptr<Core> core(new Core());
  {
    Registry& registry = Registry::get();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.cores[core->number_] = core;
  }
  std::thread([core] { core->run(); }).detach();
  return core;
}

std::shared_ptr<Core> Core::find(uint64_t number) {
  Registry& registry = Registry::get();
  std::lock_guard<std::mutex> lock(registry.mutex);
  const auto it = registry.cores.find(number);
  return it == registry.cores.end() ? nullptr : it->second.lock();
}

void Core::listen(std::function<void(Failure)> failed,
                  std::function<void(double, uint32_t)> format) {
  std::lock_guard<std::mutex> lock(mutex_);
  onFailed_ = std::move(failed);
  onFormat_ = std::move(format);
  if (wantedRate_ > 0 && onFormat_) onFormat_(wantedRate_, wantedFrames_);
}

void Core::setUnit(std::shared_ptr<Unit> unit, double rate,
                   uint32_t maxFrames) {
  auto mail = std::make_unique<Mail>();
  mail->unit = std::move(unit);
  mail->buffers = std::make_shared<Buffers>(maxFrames);
  mail->rate = rate;
  mail->maxFrames = maxFrames;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    handed_ += 1;
    buffers_.push_back(mail->buffers);
    mail_ = std::move(mail);
  }
  wake_.post();
}

bool Core::waitUntilTaken(int64_t timeoutNs) {
  std::unique_lock<std::mutex> lock(mutex_);
  return takenChanged_.wait_for(lock, std::chrono::nanoseconds(timeoutNs),
                                [this] { return taken_ == handed_; });
}

void Core::close() {
  open_.store(false, std::memory_order_release);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    onFailed_ = nullptr;
    onFormat_ = nullptr;
  }
  {
    Registry& registry = Registry::get();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.cores.erase(number_);
  }
  stop_.store(true, std::memory_order_release);
  wake_.post();
}

void Core::check(int64_t now) {
  if (failure() != Failure::none ||
      !open_.load(std::memory_order_acquire)) {
    return;
  }
  // The block first, its time after it: read the other way round, the time
  // could be that of an earlier block.
  const bool busy = done_.load(std::memory_order_acquire) <
                    asked_.load(std::memory_order_acquire);
  const int64_t askedAt = askedAt_.load(std::memory_order_acquire);
  if (busy) {
    const int64_t limit = offline_.load(std::memory_order_relaxed)
                              ? kOfflineHangNs
                              : kHangNs;
    if (now - askedAt > limit) fail(Failure::hangs);
    return;
  }
  if (ping_.load(std::memory_order_acquire)) {
    if (now - pingedAt_.load(std::memory_order_relaxed) > kHangNs) {
      fail(Failure::hangs);
    }
    return;
  }
  if (now - askedAt > kPingNs) {
    pingedAt_.store(now, std::memory_order_relaxed);
    ping_.store(true, std::memory_order_release);
    wake_.post();
  }
}

void Core::ping() {
  if (ping_.load(std::memory_order_acquire)) return;
  pingedAt_.store(nowNs(), std::memory_order_relaxed);
  ping_.store(true, std::memory_order_release);
  wake_.post();
}

void Core::fail(Failure failure) {
  Failure none = Failure::none;
  if (!failure_.compare_exchange_strong(none, failure)) return;
  std::lock_guard<std::mutex> lock(mutex_);
  if (onFailed_) onFailed_(failure);
}

// ############################################################################
// The node

bool Core::claim(const void* node) {
  const void* expected = nullptr;
  return node_.compare_exchange_strong(expected, node) || expected == node;
}

void Core::release(const void* node) {
  const void* expected = node;
  node_.compare_exchange_strong(expected, nullptr);
}

void Core::setFormat(double rate, uint32_t maxFrames) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (rate == wantedRate_ && maxFrames == wantedFrames_) return;
  wantedRate_ = rate;
  wantedFrames_ = maxFrames;
  open_.store(false, std::memory_order_release);
  if (onFormat_) onFormat_(rate, maxFrames);
}

void Core::ask(uint32_t frames, bool offline) {
  frames_ = frames;
  offline_.store(offline, std::memory_order_relaxed);
  askedAt_.store(nowNs(), std::memory_order_release);
  asked_.store(asked_.load(std::memory_order_relaxed) + 1,
               std::memory_order_release);
  wake_.post();
}

Core::Block Core::await(int64_t deadlineNs) {
  const uint64_t asked = asked_.load(std::memory_order_relaxed);
  while (done_.load(std::memory_order_acquire) < asked) {
    if (nowNs() >= deadlineNs) {
      late_.fetch_add(1, std::memory_order_relaxed);
      return Block();
    }
    // A count left by an earlier block that came late ends a wait early; the
    // loop looks again.
    ready_.waitUntil(deadlineNs);
  }
  return result_;
}

// ############################################################################
// The thread

void Core::run() {
#if !defined(_WIN32)
  pthread_setname_np("aud.host.plugin");
#endif
  WorkgroupMember workgroup;
  while (true) {
    wake_.wait();
    if (stop_.load(std::memory_order_acquire)) break;
    if (takeMail()) {
      // The first call into a plugin takes longer than a block allows: its
      // process and the way there are cold. Nobody waits for this one.
      workgroup.follow();
      warmUp();
    }
    publish();
    if (done_.load(std::memory_order_relaxed) <
        asked_.load(std::memory_order_acquire)) {
      workgroup.follow();
      renderBlock();
    }
    if (ping_.load(std::memory_order_acquire)) {
      const bool there = unit_ == nullptr || unit_->alive();
      ping_.store(false, std::memory_order_release);
      if (!there) fail(Failure::ended);
    }
  }
  workgroup.leave();
  unit_ = nullptr;
  std::lock_guard<std::mutex> lock(mutex_);
  mail_ = nullptr;
}

// Takes over what the control side sent; whether that is a new unit.
bool Core::takeMail() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mail_ == nullptr) return false;
  unit_ = std::move(mail_->unit);
  current_ = std::move(mail_->buffers);
  rate_ = mail_->rate;
  maxFrames_ = mail_->maxFrames;
  clockFrames_ = 0;
  mail_ = nullptr;
  fresh_ = handed_;
  return unit_ != nullptr;
}

void Core::warmUp() {
  const uint32_t frames = std::min(maxFrames_, kWarmUpFrames);
  if (unit_->render(nullptr, 0, frames, current_->left.data(),
                    current_->right.data()) == Rendered::gone) {
    fail(Failure::ended);
  }
}

// Lets the node have the unit. Without one the node stays silent. The graph
// may have asked for another format meanwhile; the next unit is on its way
// then.
void Core::publish() {
  if (fresh_ == 0) return;
  std::lock_guard<std::mutex> lock(mutex_);
  const bool fits = unit_ != nullptr && rate_ == wantedRate_ &&
                    maxFrames_ == wantedFrames_;
  if (fits) askedAt_.store(nowNs(), std::memory_order_relaxed);
  open_.store(fits, std::memory_order_release);
  taken_ = fresh_;
  fresh_ = 0;
  takenChanged_.notify_all();
}

void Core::renderBlock() {
  Block block;
  bool gone = false;
  if (unit_ != nullptr && frames_ <= maxFrames_ &&
      failure() == Failure::none) {
    followClock(frames_);
    block.rendered = unit_->render(midi_.data(), midi_.count(), frames_,
                                   current_->left.data(),
                                   current_->right.data());
    block.left = current_->left.data();
    block.right = current_->right.data();
    gone = block.rendered == Rendered::gone;
  }
  block.inTime = true;
  result_ = block;
  // A ping that waited behind this block counts from now on.
  pingedAt_.store(nowNs(), std::memory_order_relaxed);
  done_.fetch_add(1, std::memory_order_release);
  ready_.post();
  if (gone) fail(Failure::ended);
}

#if !defined(_WIN32)
// Tells the scheduler how often the thread runs and how long it may take.
void Core::followClock(uint32_t frames) {
  if (frames == clockFrames_) return;
  // Blocks of varying sizes: the larger one counts, half of it is no news.
  if (frames < clockFrames_ && frames * 2 > clockFrames_) return;
  clockFrames_ = frames;
  const double ticks =
      frames / rate_ * 1e9 * kTimebase.denom / kTimebase.numer;
  thread_time_constraint_policy_data_t policy{
      static_cast<uint32_t>(ticks), static_cast<uint32_t>(ticks * 0.3),
      static_cast<uint32_t>(ticks * 0.9), 1};
  thread_policy_set(pthread_mach_thread_np(pthread_self()),
                    THREAD_TIME_CONSTRAINT_POLICY,
                    reinterpret_cast<thread_policy_t>(&policy),
                    THREAD_TIME_CONSTRAINT_POLICY_COUNT);
}
#endif

}  // namespace aud_host
