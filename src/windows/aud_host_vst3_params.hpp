// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The way of parameters between the thread of the plugins and the one that
// renders. VST3 keeps the two halves of a plugin apart: the controller knows
// every value, the processor hears of a change with the next block. Nothing
// here allocates or waits on the side of the render.

#ifndef AUD_HOST_VST3_PARAMS_HPP
#define AUD_HOST_VST3_PARAMS_HPP

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

namespace aud_host {

using Steinberg::int32;
using Steinberg::tresult;
using Steinberg::Vst::ParamID;
using Steinberg::Vst::ParamValue;

struct ParamEdit {
  ParamID id = 0;
  double value = 0;
};

// The values of one parameter within a block.
class ParamPoints final
    : public Steinberg::U::ImplementsNonDestroyable<
          Steinberg::U::Directly<Steinberg::Vst::IParamValueQueue>> {
 public:
  static constexpr int32 kCapacity = 32;

  void start(ParamID id) {
    id_ = id;
    count_ = 0;
  }
  bool full() const { return count_ == kCapacity; }

  ParamID PLUGIN_API getParameterId() override { return id_; }
  int32 PLUGIN_API getPointCount() override { return count_; }
  tresult PLUGIN_API getPoint(int32 index, int32& offset,
                              ParamValue& value) override {
    if (index < 0 || index >= count_) return Steinberg::kInvalidArgument;
    offset = points_[size_t(index)].offset;
    value = points_[size_t(index)].value;
    return Steinberg::kResultOk;
  }
  // The points stay in their order; the last one of too many counts.
  tresult PLUGIN_API addPoint(int32 offset, ParamValue value,
                              int32& index) override {
    if (count_ > 0) {
      offset = std::max(offset, points_[size_t(count_ - 1)].offset);
    }
    if (!full()) count_ += 1;
    index = count_ - 1;
    points_[size_t(index)] = {offset, value};
    return Steinberg::kResultOk;
  }

 private:
  struct Point {
    int32 offset = 0;
    double value = 0;
  };
  ParamID id_ = 0;
  int32 count_ = 0;
  std::array<Point, kCapacity> points_;
};

// The parameters that change within a block.
class ParamBlock final
    : public Steinberg::U::ImplementsNonDestroyable<
          Steinberg::U::Directly<Steinberg::Vst::IParameterChanges>> {
 public:
  static constexpr int32 kCapacity = 256;

  void clear() { count_ = 0; }
  // Adds a value; of too many of one parameter the last counts.
  void add(ParamID id, int32 offset, double value) {
    int32 index = 0;
    auto* points = addParameterData(id, index);
    if (points != nullptr) points->addPoint(offset, value, index);
  }
  // Adds a value at the next frame that the parameter has free, up to `last`;
  // false when there is no room.
  bool append(ParamID id, int32 last, double value) {
    int32 index = 0;
    auto* points = static_cast<ParamPoints*>(addParameterData(id, index));
    if (points == nullptr || points->full()) return false;
    points->addPoint(std::min(points->getPointCount(), last), value, index);
    return true;
  }

  int32 PLUGIN_API getParameterCount() override { return count_; }
  Steinberg::Vst::IParamValueQueue* PLUGIN_API
  getParameterData(int32 index) override {
    return index < 0 || index >= count_ ? nullptr : &all_[size_t(index)];
  }
  Steinberg::Vst::IParamValueQueue* PLUGIN_API
  addParameterData(const ParamID& id, int32& index) override {
    for (index = 0; index < count_; ++index) {
      if (all_[size_t(index)].getParameterId() == id) {
        return &all_[size_t(index)];
      }
    }
    if (count_ == kCapacity) return nullptr;
    count_ += 1;
    all_[size_t(index)].start(id);
    return &all_[size_t(index)];
  }

 private:
  const std::unique_ptr<ParamPoints[]> all_{new ParamPoints[kCapacity]};
  int32 count_ = 0;
};

// Which parameter a controller of a channel moves; a plugin hears of no
// controller otherwise.
struct MidiMap {
  static constexpr ParamID kNone = 0xFFFFFFFF;
  struct Program {
    ParamID id = kNone;
    int32 steps = 0;
  };
  MidiMap() {
    for (auto& channel : params) channel.fill(kNone);
  }
  std::array<std::array<ParamID, Steinberg::Vst::kCountCtrlNumber>, 16> params;
  std::array<Program, 16> programs;
};

// What the thread of the plugins sends to the render.
class EditBox {
 public:
  // [ui]
  void push(ParamEdit edit) {
    std::lock_guard<std::mutex> lock(mutex_);
    waiting_.push_back(edit);
    pushed_ += 1;
  }
  void setMap(std::shared_ptr<const MidiMap> map) {
    std::lock_guard<std::mutex> lock(mutex_);
    map_ = std::move(map);
    fresh_ = true;
  }
  // Whether the processor heard of everything.
  bool settled() {
    std::lock_guard<std::mutex> lock(mutex_);
    return settled_.load(std::memory_order_acquire) == pushed_;
  }

  // Moves what waits into the block, several values of one parameter to frames
  // one after the other, and takes the map if there is a new one. What finds
  // no room waits for the next block. Tells how many it moved. [realtime]
  uint32_t take(ParamBlock& block, std::shared_ptr<const MidiMap>& map,
                uint32_t frames);
  // The processor heard of `count` more. [realtime]
  void settle(uint32_t count) {
    settled_.fetch_add(count, std::memory_order_release);
  }

 private:
  std::mutex mutex_;
  std::vector<ParamEdit> waiting_;
  std::shared_ptr<const MidiMap> map_;
  bool fresh_ = false;  // the render does not have the map yet
  uint64_t pushed_ = 0;
  std::atomic<uint64_t> settled_{0};
};

// What the render tells the thread of the plugins; of too much the newest is
// lost.
class EditRing {
 public:
  // [realtime]
  void push(ParamEdit edit) {
    const uint32_t end = end_.load(std::memory_order_relaxed);
    if (end - begin_.load(std::memory_order_acquire) == kCapacity) return;
    items_[end % kCapacity] = edit;
    end_.store(end + 1, std::memory_order_release);
  }
  // [ui]
  bool pop(ParamEdit* out) {
    const uint32_t begin = begin_.load(std::memory_order_relaxed);
    if (begin == end_.load(std::memory_order_acquire)) return false;
    *out = items_[begin % kCapacity];
    begin_.store(begin + 1, std::memory_order_release);
    return true;
  }
  // [any thread]
  bool empty() const {
    return begin_.load(std::memory_order_acquire) ==
           end_.load(std::memory_order_acquire);
  }

 private:
  static constexpr uint32_t kCapacity = 1024;
  std::array<ParamEdit, kCapacity> items_;
  std::atomic<uint32_t> begin_{0};
  std::atomic<uint32_t> end_{0};
};

inline uint32_t EditBox::take(ParamBlock& block,
                              std::shared_ptr<const MidiMap>& map,
                              uint32_t frames) {
  std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
  if (!lock) return 0;
  // The one of before goes back, so that it does not end here.
  if (fresh_) map.swap(map_);
  fresh_ = false;
  const int32 last = frames == 0 ? 0 : int32(frames) - 1;
  size_t moved = 0;
  while (moved < waiting_.size() &&
         block.append(waiting_[moved].id, last, waiting_[moved].value)) {
    moved += 1;
  }
  waiting_.erase(waiting_.begin(), waiting_.begin() + ptrdiff_t(moved));
  return uint32_t(moved);
}

}  // namespace aud_host

#endif  // AUD_HOST_VST3_PARAMS_HPP
