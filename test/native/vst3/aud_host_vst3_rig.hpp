// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A hosted plugin as Dart sees it, and the nodes of a graph that play such
// plugins, block by block or by the clock of a device that is none.

#ifndef AUD_HOST_VST3_RIG_HPP
#define AUD_HOST_VST3_RIG_HPP

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "aud_audio_host.h"
#include "aud_host_vst3_places.hpp"
#include "aud_test.hpp"
#include "fake_unit.hpp"

namespace aud_test {

using aud_host::eventually;
using aud_host::nowNs;

// The block that Windows grants an app that shares its device.
constexpr uint32_t kFrames = 480;
constexpr double kRate = 48000;
constexpr int64_t kBlockNs = 10'000'000;

constexpr uint32_t noteOn(int note, int velocity = 100) {
  return 0x20900000 | uint32_t(note) << 8 | uint32_t(velocity);
}


struct Hosted {
  AudHostPlugin* plugin;
  std::mutex mutex;
  std::vector<std::pair<int32_t, int64_t>> events;
  int64_t failedAt = 0;
  int64_t token = 0;

  explicit Hosted(const char* id, const std::string* state = nullptr) {
    plugin = aud_host_plugin_create(
        id,
        state == nullptr ? nullptr
                         : reinterpret_cast<const uint8_t*>(state->data()),
        state == nullptr ? 0 : state->size(),
        [](void* user, int32_t event, int64_t value) {
          auto* self = static_cast<Hosted*>(user);
          std::lock_guard<std::mutex> lock(self->mutex);
          self->events.push_back({event, value});
          if (event == AUD_HOST_EVENT_STATUS &&
              value == AUD_HOST_STATUS_FAILED) {
            self->failedAt = nowNs();
          }
        },
        this);
  }
  ~Hosted() { aud_host_plugin_destroy(plugin); }

  int32_t status() { return aud_host_plugin_status(plugin); }
  std::pair<int32_t, std::string> error() {
    AudHostBytes bytes;
    aud_host_plugin_error(plugin, &bytes);
    const int32_t code = bytes.code;
    return {code, take(&bytes, bytes.message)};
  }
  bool becomes(int32_t wanted, double seconds = 20) {
    if (eventually([&] { return status() == wanted; }, seconds)) return true;
    const auto [code, message] = error();
    std::printf("  status %d, error %d: %s\n", status(), code,
                message.c_str());
    return false;
  }
  int count(int32_t event, int64_t value) {
    std::lock_guard<std::mutex> lock(mutex);
    return int(std::count(events.begin(), events.end(),
                          std::make_pair(event, value)));
  }
  // The code and the bytes that answer a request.
  template <typename Request>
  std::pair<int32_t, std::string> ask(Request request, double seconds = 5) {
    const int64_t mine = ++token;
    request(plugin, mine);
    AUD_CHECK(eventually(
        [&] { return count(AUD_HOST_EVENT_ANSWER, mine) == 1; }, seconds));
    return answer(mine);
  }
  std::pair<int32_t, std::string> answer(int64_t of) {
    AudHostBytes bytes;
    aud_host_plugin_take_answer(plugin, of, &bytes);
    const int32_t code = bytes.code;
    return {code, take(&bytes, nullptr)};
  }
  std::pair<int32_t, std::string> state() {
    return ask([](auto* p, int64_t t) { aud_host_plugin_save(p, t); });
  }
  int32_t restore(const std::string& bytes) {
    return ask([&](auto* p, int64_t t) {
             aud_host_plugin_restore(
                 p, t, reinterpret_cast<const uint8_t*>(bytes.data()),
                 bytes.size());
           }).first;
  }
  std::string params(int32_t first, int32_t count) {
    return ask([=](auto* p, int64_t t) {
             aud_host_plugin_params(p, t, first, count);
           }).second;
  }
  int32_t set(const char* id, double position) {
    return ask([=](auto* p, int64_t t) {
             aud_host_plugin_set_param(p, t, id, position);
           }).first;
  }
  int32_t show(const char* title = nullptr) {
    return ask([=](auto* p, int64_t t) {
             aud_host_plugin_show_surface(p, t, title);
           }).first;
  }
  std::string changes() {
    AudHostBytes bytes;
    aud_host_plugin_take_changes(plugin, &bytes);
    return take(&bytes, nullptr);
  }
  std::string lastState() {
    AudHostBytes bytes;
    aud_host_plugin_last_state(plugin, &bytes);
    return take(&bytes, nullptr);
  }

 private:
  // The message if one is given, else the bytes; frees both.
  static std::string take(AudHostBytes* bytes, const char* message) {
    const std::string text =
        message != nullptr
            ? std::string(message)
            : std::string(reinterpret_cast<const char*>(bytes->data),
                          bytes->size);
    aud_host_free_bytes(bytes);
    return text;
  }
};

struct Graph {
  AudHostApi api{};
  const AudNodeDescriptor* type = nullptr;
  std::vector<void*> nodes;
  std::vector<std::vector<uint32_t>> words;
  std::vector<std::vector<float>> last;
  std::vector<int> silentBlocks;
  int64_t position = 0;
  double rate = kRate;
  int64_t longest = 0;  // of all callbacks
  int late = 0;         // callbacks longer than the block

  Graph() {
    api.struct_size = sizeof(AudHostApi);
    api.abi_major = AUD_ABI_VERSION_MAJOR;
    api.abi_minor = AUD_ABI_VERSION_MINOR;
    api.host = this;
    api.register_node_type = [](void* host, const AudNodeDescriptor* d) {
      static_cast<Graph*>(host)->type = d;
      return int32_t(AUD_OK);
    };
    api.report = [](void*, void*, int32_t, uint32_t) {};
    aud_audio_host_register(&api);
  }
  ~Graph() {
    for (void* node : nodes) type->vtable->destroy(node);
  }
  void add(Hosted& hosted) {
    void* node = type->vtable->create(type, &api);
    nodes.push_back(node);
    words.emplace_back();
    last.emplace_back(kFrames * 2);
    silentBlocks.push_back(0);
    prepare(nodes.size() - 1, rate);
    const auto number = std::to_string(aud_host_plugin_number(hosted.plugin));
    AUD_CHECK(type->vtable->set_string(node, 0, number.c_str()) == AUD_OK);
  }
  void prepare(size_t node, double to) {
    rate = to;
    AudPrepareInfo info{};
    info.struct_size = sizeof(info);
    info.sample_rate = to;
    info.max_frames = 512;
    type->vtable->prepare(nodes[node], &info);
  }
  // [audio thread]
  void render(uint32_t flags = 0, uint32_t offset = 0) {
    for (size_t i = 0; i < nodes.size(); ++i) {
      float* channels[2] = {last[i].data(), last[i].data() + kFrames};
      AudAudioBus bus{sizeof(AudAudioBus), 2, channels};
      AudEvent events[8];
      uint32_t count = 0;
      for (uint32_t word : words[i]) {
        events[count++] = aud_event_ump(&word, 1, offset, 0);
      }
      words[i].clear();
      AudProcessContext context{};
      context.struct_size = sizeof(context);
      context.frames = kFrames;
      context.sample_rate = rate;
      context.sample_position = position;
      context.flags = flags;
      context.num_output_buses = 1;
      context.outputs = &bus;
      context.num_events = count;
      context.events = events;
      type->vtable->process(nodes[i], &context);
      const bool silent = std::all_of(last[i].begin(), last[i].end(),
                                      [](float x) { return x == 0; });
      silentBlocks[i] = silent ? silentBlocks[i] + 1 : 0;
    }
    position += kFrames;
  }
  // Renders until node 0 gave `frames` frames of its left channel.
  std::vector<float> sound(size_t frames, uint32_t offset = 0) {
    std::vector<float> all;
    while (all.size() < frames) {
      render(AUD_PROCESS_OFFLINE, offset);
      all.insert(all.end(), last[0].begin(), last[0].begin() + kFrames);
    }
    return all;
  }
  // Plays for `seconds` by the clock; `at` runs before each block.
  template <typename At>
  void play(double seconds, At at) {
    const int blocks = int(seconds * rate / kFrames);
    aud_host::onAudioThread(kBlockNs, [&] {
      aud_host::Semaphore clock;
      const int64_t begin = nowNs();
      for (int i = 0; i < blocks; ++i) {
        const int64_t due = begin + i * kBlockNs;
        while (nowNs() < due) clock.waitUntil(due);
        at(i);
        const int64_t start = nowNs();
        render();
        const int64_t took = nowNs() - start;
        longest = std::max(longest, took);
        if (took > kBlockNs) late += 1;
      }
    });
  }
};

// A plugin with the node that plays it, ready.
struct Played {
  Hosted hosted;
  Graph graph;
  explicit Played(const char* id = kUnitId, const std::string* state = nullptr)
      : hosted(id, state) {
    graph.add(hosted);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  }
};

inline float peakOf(const std::vector<float>& sound) {
  float peak = 0;
  for (float x : sound) peak = std::max(peak, std::fabs(x));
  return peak;
}

inline bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

}  // namespace aud_test

#endif  // AUD_HOST_VST3_RIG_HPP
