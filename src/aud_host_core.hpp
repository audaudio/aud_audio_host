// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Where a plugin and the audio thread meet. A core owns a real-time thread
// that alone calls the plugin: the audio thread hands it a block, wakes it
// and waits for that same block until a deadline, so a plugin adds no latency
// and one that hangs holds nobody up. A plugin that is not done in time is
// not asked again until it comes back.
//
// A core outlives both sides: the plugin and the node each hold it, and so
// does its thread, which may still sit in a plugin that hangs after both are
// gone. Nothing here knows an audio unit; Unit is what it renders.

#ifndef AUD_HOST_CORE_HPP
#define AUD_HOST_CORE_HPP

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "aud_host_midi.hpp"

namespace aud_host {

// The monotonic clock in nanoseconds. [any thread]
int64_t nowNs();

// What a render call of a unit says.
enum class Rendered {
  ok,
  // It gave no sound this time.
  failed,
  // Its process ended; it never sounds again.
  gone,
};

// Why a core gave a unit up.
enum class Failure : int32_t { none = 0, ended = 1, hangs = 2 };

// What a core renders. Only the thread of the core calls it.
class Unit {
 public:
  virtual ~Unit() = default;
  // Renders `frames` frames into two channels, with the messages at their
  // frames.
  virtual Rendered render(const Midi* midi, uint32_t count, uint32_t frames,
                          float* left, float* right) = 0;
  // Asks a unit that does not render whether it is still there.
  virtual bool alive() { return true; }
};

// A semaphore whose wait may end early.
class Semaphore {
 public:
  Semaphore();
  ~Semaphore();
  Semaphore(const Semaphore&) = delete;
  Semaphore& operator=(const Semaphore&) = delete;
  void post();                     // [realtime]
  void wait();
  void waitUntil(int64_t timeNs);  // [realtime]

 private:
#if defined(_WIN32)
  void* handle_ = nullptr;
  void* timer_ = nullptr;  // ends a wait more exactly than its limit would
#else
  uint32_t handle_ = 0;
#endif
};

class Core : public std::enable_shared_from_this<Core> {
 public:
  // How long a unit may stay away from a live block, and from one that is
  // rendered offline, before it counts as hanging.
  static constexpr int64_t kHangNs = 500'000'000;
  static constexpr int64_t kOfflineHangNs = 5'000'000'000;

  // Creates a core and starts its thread. [control]
  static std::shared_ptr<Core> create();
  // The core with this number while the plugin has it open, or null. The
  // numbers are not guessable, so an old one from a document names nothing.
  static std::shared_ptr<Core> find(uint64_t number);

  uint64_t number() const { return number_; }

  // ..........................................................................
  // The side of the plugin [control]

  // Hears once why the core gave its unit up, on the thread that saw it, and
  // hears of every format a node asks for. Both are cleared by close().
  void listen(std::function<void(Failure)> failed,
              std::function<void(double, uint32_t)> format);
  // Hands over the unit, prepared for this format; null takes it away.
  void setUnit(std::shared_ptr<Unit> unit, double rate, uint32_t maxFrames);
  // Waits until the thread took over what setUnit() gave, warmed up; false
  // when it does not in time. From then on the node gets every note.
  bool waitUntilTaken(int64_t timeoutNs);
  // Takes the unit away: the node is silent, the thread ends once the unit
  // lets it.
  void close();
  // Whether the unit hangs, and whether one that nobody renders is still
  // there; called a few times per second.
  void check(int64_t now);
  // Lets the thread call Unit::alive() at once, also while nobody renders the
  // unit.
  void ping();
  // Gives the unit up.
  void fail(Failure failure);
  Failure failure() const { return failure_.load(std::memory_order_acquire); }
  // How long the unit sounds after its last note. [any thread]
  std::atomic<uint32_t> tailFrames{0};
  // The live blocks in which the unit was not done in time.
  uint64_t lateBlocks() const {
    return late_.load(std::memory_order_relaxed);
  }

  // ..........................................................................
  // The side of the node

  // Takes the core for one node; false when another one has it. [control]
  bool claim(const void* node);
  void release(const void* node);
  // The format of the graph; the plugin follows. [control]
  void setFormat(double rate, uint32_t maxFrames);

  // Whether a unit is there and free for a block. [realtime]
  bool idle() const {
    return open_.load(std::memory_order_acquire) &&
           failure_.load(std::memory_order_relaxed) == Failure::none &&
           done_.load(std::memory_order_acquire) ==
               asked_.load(std::memory_order_relaxed);
  }
  // Whether the unit still sits in an earlier block. [realtime]
  bool busy() const {
    return failure_.load(std::memory_order_relaxed) == Failure::none &&
           done_.load(std::memory_order_acquire) <
               asked_.load(std::memory_order_relaxed);
  }
  // The messages of the next block; only while idle. [realtime]
  MidiBlock& midi() { return midi_; }
  // Starts the block; only while idle. [realtime]
  void ask(uint32_t frames, bool offline);
  // What a block came to.
  struct Block {
    bool inTime = false;
    Rendered rendered = Rendered::failed;
    const float* left = nullptr;
    const float* right = nullptr;
  };
  // Waits for the block until `deadlineNs`. [realtime]
  Block await(int64_t deadlineNs);

 private:
  struct Buffers {
    explicit Buffers(uint32_t frames) : left(frames), right(frames) {}
    std::vector<float> left;
    std::vector<float> right;
  };
  struct Mail {
    std::shared_ptr<Unit> unit;
    std::shared_ptr<Buffers> buffers;
    double rate = 0;
    uint32_t maxFrames = 0;
  };

  Core();
  void run();
  bool takeMail();
  void warmUp();
  void publish();
  void renderBlock();
  void followClock(uint32_t frames);

  uint64_t number_ = 0;
  std::atomic<const void*> node_{nullptr};

  // Between the control side and the thread; the audio thread never locks.
  std::mutex mutex_;
  std::function<void(Failure)> onFailed_;
  std::function<void(double, uint32_t)> onFormat_;
  std::unique_ptr<Mail> mail_;
  uint64_t handed_ = 0;  // counts the units handed over, and those taken
  uint64_t taken_ = 0;
  std::condition_variable takenChanged_;
  // The audio thread may still read the buffers of an earlier format, so all
  // of them live as long as the core.
  std::vector<std::shared_ptr<Buffers>> buffers_;
  double wantedRate_ = 0;
  uint32_t wantedFrames_ = 0;

  std::atomic<bool> open_{false};
  std::atomic<bool> stop_{false};
  std::atomic<Failure> failure_{Failure::none};
  std::atomic<bool> ping_{false};
  std::atomic<int64_t> pingedAt_{0};
  std::atomic<uint64_t> late_{0};

  // One block: the audio thread writes it before asked_, the thread of the
  // core its result before done_.
  Semaphore wake_;
  Semaphore ready_;
  std::atomic<uint64_t> asked_{0};
  std::atomic<uint64_t> done_{0};
  std::atomic<int64_t> askedAt_{0};
  std::atomic<bool> offline_{false};
  MidiBlock midi_;
  uint32_t frames_ = 0;
  Block result_;

  // Of the thread alone.
  std::shared_ptr<Unit> unit_;
  std::shared_ptr<Buffers> current_;
  double rate_ = 0;
  uint32_t maxFrames_ = 0;
  uint32_t clockFrames_ = 0;
  uint64_t fresh_ = 0;  // the unit taken over and not published yet
};

}  // namespace aud_host

#endif  // AUD_HOST_CORE_HPP
