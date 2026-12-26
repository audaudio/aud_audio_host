// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The node aud.host.plugin: hands the events of a block and the audio of a
// plugin between the graph and a Core.

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "aud_audio_host.h"
#include "aud_host_core.hpp"
#include "aud_host_wait.hpp"

namespace aud_host {

namespace {

// The limit all hosting nodes of a graph share. The engine behind an
// AudHostApi is one graph.
std::shared_ptr<WaitGroup> groupOf(const void* engine) {
  static auto* mutex = new std::mutex();
  static auto* groups = new std::map<const void*, std::weak_ptr<WaitGroup>>();
  std::lock_guard<std::mutex> lock(*mutex);
  auto& slot = (*groups)[engine];
  auto group = slot.lock();
  if (group == nullptr) {
    group = std::make_shared<WaitGroup>();
    slot = group;
  }
  return group;
}

// How long the bypass takes to fade.
constexpr double kFadeSeconds = 0.005;

class Node {
 public:
  explicit Node(const AudHostApi* host)
      : host_(host), group_(groupOf(host->host)) {}

  ~Node() {
    for (auto& core : cores_) core->release(this);
  }

  // [control]
  int32_t prepare(const AudPrepareInfo& info) {
    rate_ = info.sample_rate;
    maxFrames_ = info.max_frames;
    Core* core = current_.load(std::memory_order_relaxed);
    if (core != nullptr) core->setFormat(rate_, maxFrames_);
    return AUD_OK;
  }

  // [control] The audio thread may be in the core of before, so the node
  // keeps every core it had.
  int32_t setString(uint32_t key, const char* value) {
    if (key != AUD_HOST_KEY_PLUGIN || value == nullptr) {
      return AUD_ERROR_INVALID_ARGUMENT;
    }
    auto core = Core::find(std::strtoull(value, nullptr, 10));
    if (core == nullptr) {
      current_.store(nullptr, std::memory_order_release);
      return AUD_OK;
    }
    if (!core->claim(this)) return AUD_ERROR_STATE;
    if (std::find(cores_.begin(), cores_.end(), core) == cores_.end()) {
      cores_.push_back(core);
    }
    if (rate_ > 0) core->setFormat(rate_, maxFrames_);
    current_.store(core.get(), std::memory_order_release);
    return AUD_OK;
  }

  // [control]
  uint32_t tail() const {
    const Core* core = current_.load(std::memory_order_relaxed);
    return core == nullptr ? 0 : core->tailFrames.load();
  }

  // [realtime]
  void reset() { silence_ = true; }

  // [realtime]
  void setParam(uint32_t index, float value) {
    if (index == AUD_HOST_PARAM_BYPASS) target_ = value >= 0.5f ? 0.0f : 1.0f;
  }

  // [realtime]
  void process(const AudProcessContext& context) {
    float* left = context.outputs[0].channels[0];
    float* right = context.outputs[0].channels[1];
    const bool offline = (context.flags & AUD_PROCESS_OFFLINE) != 0;
    const int64_t now = nowNs();
    Core* core = current_.load(std::memory_order_acquire);
    if (core != heard_) {
      heard_ = core;
      ledger_ = MidiLedger();
      member_.needNs = 0;
    }
    const bool asks = core != nullptr && core->idle();
    const auto blockNs =
        static_cast<int64_t>(context.frames / context.sample_rate * 1e9);
    const int64_t deadline =
        group_->enter(member_, context.sample_position, blockNs, now, asks);

    MidiBlock& midi = asks ? core->midi() : missed_;
    collect(context, midi, asks);
    if (!asks) {
      // Loading and gone are no news; a plugin that is still busy with an
      // earlier block is.
      if (core != nullptr && core->busy()) report(AUD_ERROR_UNDERFLOW);
      return clear(context, left, right);
    }
    core->ask(context.frames, offline);
    const Core::Block block =
        core->await(offline ? now + Core::kOfflineHangNs : deadline);
    if (!block.inTime) {
      report(AUD_ERROR_UNDERFLOW);
      return clear(context, left, right);
    }
    if (!offline) WaitGroup::took(member_, nowNs() - now);
    if (block.rendered != Rendered::ok) {
      if (block.rendered == Rendered::failed) report(AUD_ERROR_FAILED);
      return clear(context, left, right);
    }
    copy(context, block, left, right);
  }

 private:
  // [realtime] Turns the events into the messages of the block. Without a
  // plugin that listens, keeps what it has to hear later.
  void collect(const AudProcessContext& context, MidiBlock& midi, bool asks) {
    midi.clear();
    if (asks) {
      if (silence_) {
        ledger_.silence(midi);
        for (uint8_t c = 0; c < 16; ++c) midi.add(0, 0xB0 | c, 120);
        silence_ = false;
      }
      ledger_.catchUp(midi);
    }
    fadeAt_ = 0;
    uint32_t dropped = 0;
    for (uint32_t i = 0; i < context.num_events; ++i) {
      const AudEvent& event = context.events[i];
      if (event.type == AUD_EVENT_PARAM) {
        setParam(event.words[0], aud_event_param_value(&event));
        fadeAt_ = event.sample_offset;
        continue;
      }
      if (event.type != AUD_EVENT_UMP) continue;
      const uint32_t from = midi.count();
      const uint32_t offset =
          std::min(event.sample_offset, context.frames - 1);
      // Nothing overtakes what the plugin still has to hear.
      const bool listens = asks && !ledger_.waiting();
      if (listens && toMidi1(event.words, offset, midi)) {
        for (uint32_t k = from; k < midi.count(); ++k) ledger_.deliver(midi[k]);
        continue;
      }
      if (asks) {
        // No room: what of it went in is delivered, all of it is missed.
        for (uint32_t k = from; k < midi.count(); ++k) ledger_.deliver(midi[k]);
        dropped += 1;
      }
      missed_.clear();
      toMidi1(event.words, 0, missed_);
      for (uint32_t k = 0; k < missed_.count(); ++k) ledger_.miss(missed_[k]);
    }
    if (dropped > 0) {
      host_->report(host_->host, this, AUD_ERROR_QUEUE_FULL, dropped);
    }
  }

  // [realtime]
  void clear(const AudProcessContext& context, float* left, float* right) {
    std::memset(left, 0, sizeof(float) * context.frames);
    std::memset(right, 0, sizeof(float) * context.frames);
    gain_ = target_;
  }

  // [realtime] The audio of the plugin, faded while the bypass changes.
  void copy(const AudProcessContext& context, const Core::Block& block,
            float* left, float* right) {
    const auto step =
        static_cast<float>(1 / (kFadeSeconds * context.sample_rate));
    for (uint32_t i = 0; i < context.frames; ++i) {
      if (gain_ != target_ && i >= fadeAt_) {
        gain_ = gain_ < target_ ? std::min(target_, gain_ + step)
                                : std::max(target_, gain_ - step);
      }
      left[i] = block.left[i] * gain_;
      right[i] = block.right[i] * gain_;
    }
  }

  void report(int32_t code) { host_->report(host_->host, this, code, 1); }

  const AudHostApi* host_;
  const std::shared_ptr<WaitGroup> group_;
  std::vector<std::shared_ptr<Core>> cores_;  // [control]
  std::atomic<Core*> current_{nullptr};
  double rate_ = 0;
  uint32_t maxFrames_ = 0;

  // [realtime]
  Core* heard_ = nullptr;
  WaitMember member_;
  MidiLedger ledger_;
  MidiBlock missed_;
  bool silence_ = false;
  float gain_ = 1;
  float target_ = 1;
  uint32_t fadeAt_ = 0;
};

// ............................................................................

Node* of(void* instance) { return static_cast<Node*>(instance); }

const AudNodeVTable kVTable = {
    sizeof(AudNodeVTable),
    [](const AudNodeDescriptor*, const AudHostApi* host) -> void* {
      return new (std::nothrow) Node(host);
    },
    [](void* instance) { delete of(instance); },
    [](void* instance, const AudPrepareInfo* info) {
      return of(instance)->prepare(*info);
    },
    [](void* instance, uint32_t) { of(instance)->reset(); },
    [](void* instance, uint32_t index, float value) {
      of(instance)->setParam(index, value);
    },
    [](void* instance, const AudProcessContext* context) {
      of(instance)->process(*context);
    },
    [](void* instance, uint32_t key, const char* value) {
      return of(instance)->setString(key, value);
    },
    nullptr,
    [](void* instance) { return of(instance)->tail(); },
    nullptr,
    nullptr,
};

const AudBusDescriptor kOutputs[] = {
    {sizeof(AudBusDescriptor), "out", "Output", AUD_BUS_MAIN, 2, 2, 2},
};

const AudEventPortDescriptor kInputs[] = {
    {sizeof(AudEventPortDescriptor), "midi", "MIDI", AUD_EVENT_PORT_MIDI, 0},
};

const AudParamDescriptor kParams[] = {
    {sizeof(AudParamDescriptor), "bypass", "Bypass", "", 0, 1, 0,
     AUD_PARAM_AUTOMATABLE | AUD_PARAM_STEPPED | AUD_PARAM_BOOLEAN, 2, 0},
};

const AudStringKeyDescriptor kKeys[] = {
    {sizeof(AudStringKeyDescriptor), AUD_HOST_KEY_PLUGIN, "plugin",
     "Number of a plugin"},
};

const AudNodeDescriptor kDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_HOST_PLUGIN_TYPE_ID,
    "Hosted plugin",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS | AUD_NODE_CAP_STRINGS |
        AUD_NODE_CAP_TAIL,
    0,
    0,
    1,
    nullptr,
    kOutputs,
    1,
    0,
    kInputs,
    nullptr,
    1,
    1,
    kParams,
    kKeys,
    &kVTable,
};

}  // namespace

}  // namespace aud_host

AUD_EXPORT int32_t aud_audio_host_register(const AudHostApi* host) {
  if (host == nullptr || host->register_node_type == nullptr) {
    return AUD_ERROR_INVALID_ARGUMENT;
  }
  if (host->abi_major != AUD_ABI_VERSION_MAJOR) return AUD_ERROR_ABI_MAJOR;
  if (host->struct_size < sizeof(AudHostApi)) return AUD_ERROR_ABI_MINOR;
  return host->register_node_type(host->host, &aud_host::kDescriptor);
}
