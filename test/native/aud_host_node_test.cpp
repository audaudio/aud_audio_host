// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include <string>

#include "aud_audio_host.h"
#include "aud_test.hpp"
#include "fake_unit.hpp"

using namespace aud_host;

namespace {

constexpr int64_t kMs = 1'000'000;
constexpr uint32_t kFrames = 1024;  // 21 ms, coarse enough for a busy machine
constexpr double kRate = 48000;

const AudNodeDescriptor* type = nullptr;

// An engine that knows as much of the ABI as the node uses.
struct Engine {
  AudHostApi api{};
  int underflows = 0;
  int fails = 0;
  int dropped = 0;
  int64_t position = 0;

  Engine() {
    api.struct_size = sizeof(AudHostApi);
    api.abi_major = AUD_ABI_VERSION_MAJOR;
    api.abi_minor = AUD_ABI_VERSION_MINOR;
    api.host = this;
    api.register_node_type = [](void*, const AudNodeDescriptor* d) {
      type = d;
      return static_cast<int32_t>(AUD_OK);
    };
    api.report = [](void* host, void*, int32_t code, uint32_t count) {
      auto* self = static_cast<Engine*>(host);
      if (code == AUD_ERROR_UNDERFLOW) self->underflows += int(count);
      if (code == AUD_ERROR_FAILED) self->fails += int(count);
      if (code == AUD_ERROR_QUEUE_FULL) self->dropped += int(count);
    };
    AUD_CHECK(aud_audio_host_register(&api) == AUD_OK);
  }
};

struct NodeRig {
  Engine& engine;
  std::shared_ptr<Core> core = Core::create();
  std::shared_ptr<FakeUnit> unit = std::make_shared<FakeUnit>();
  void* node;
  std::vector<AudEvent> events;
  std::vector<float> left = std::vector<float>(kFrames);
  std::vector<float> right = std::vector<float>(kFrames);

  explicit NodeRig(Engine& e, bool ready = true) : engine(e) {
    node = type->vtable->create(type, &e.api);
    AudPrepareInfo info{};
    info.struct_size = sizeof(info);
    info.sample_rate = kRate;
    info.max_frames = kFrames;
    AUD_CHECK(type->vtable->prepare(node, &info) == AUD_OK);
    AUD_CHECK(attach(core->number()) == AUD_OK);
    if (ready) makeReady();
  }
  ~NodeRig() {
    type->vtable->destroy(node);
    core->close();
  }

  int32_t attach(uint64_t number) {
    return type->vtable->set_string(node, AUD_HOST_KEY_PLUGIN,
                                    std::to_string(number).c_str());
  }
  void makeReady() {
    core->setUnit(unit, kRate, kFrames);
    AUD_CHECK(eventually([&] { return core->idle(); }));
  }
  void ump(uint32_t word, uint32_t offset = 0) {
    events.push_back(aud_event_ump(&word, 1, offset, 0));
  }
  // Renders at the position of the engine; the caller moves it on.
  void render(uint32_t flags = 0) {
    float* channels[2] = {left.data(), right.data()};
    AudAudioBus bus{sizeof(AudAudioBus), 2, channels};
    AudProcessContext context{};
    context.struct_size = sizeof(context);
    context.frames = kFrames;
    context.sample_rate = kRate;
    context.sample_position = engine.position;
    context.flags = flags;
    context.num_output_buses = 1;
    context.outputs = &bus;
    context.num_events = uint32_t(events.size());
    context.events = events.data();
    left.assign(kFrames, 99);
    type->vtable->process(node, &context);
    events.clear();
  }
  void next(uint32_t flags = 0) {
    render(flags);
    engine.position += kFrames;
  }
};

}  // namespace

AUD_TEST(the_type_is_registered) {
  Engine engine;
  AUD_CHECK(std::string(type->type_id) == "aud.host.plugin");
  AUD_CHECK(type->num_input_buses == 0 && type->num_output_buses == 1);
  AUD_CHECK((type->capabilities & AUD_NODE_CAP_LATENCY) == 0);
  AUD_CHECK(aud_audio_host_register(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AudHostApi other = engine.api;
  other.abi_major += 1;
  AUD_CHECK(aud_audio_host_register(&other) == AUD_ERROR_ABI_MAJOR);
  other = engine.api;
  other.struct_size = 8;
  AUD_CHECK(aud_audio_host_register(&other) == AUD_ERROR_ABI_MINOR);
}

AUD_TEST(a_node_is_silent_until_its_plugin_is_ready) {
  Engine engine;
  NodeRig rig(engine, false);
  rig.ump(0x20B04064);          // the pedal, pressed while it loads
  rig.ump(0x20903C64);          // a note nobody hears
  rig.next();
  AUD_CHECK(rig.left[0] == 0 && rig.right[kFrames - 1] == 0);
  AUD_CHECK(engine.underflows == 0);
  rig.makeReady();
  rig.next();
  AUD_CHECK(rig.left[0] == 0.5f);
  const auto heard = rig.unit->take();
  AUD_CHECK(heard.size() == 1 && heard[0].bytes[0] == 0xB0);
}

AUD_TEST(events_reach_the_plugin_at_their_frame) {
  Engine engine;
  NodeRig rig(engine);
  rig.ump(0x20903C64, 37);
  rig.ump(0x20803C00, 900);
  rig.next();
  const auto heard = rig.unit->take();
  AUD_CHECK(heard.size() == 2 && heard[0].offset == 37 &&
            heard[1].offset == 900);
}

AUD_TEST(two_plugins_that_hang_at_once_share_the_wait) {
  Engine engine;
  NodeRig a(engine), b(engine), healthy(engine);
  const auto renderAll = [&] {
    const int64_t start = nowNs();
    a.render();
    b.render();
    healthy.render();
    engine.position += kFrames;
    return nowNs() - start;
  };
  const auto blockNs = static_cast<int64_t>(kFrames / kRate * 1e9);
  onAudioThread(blockNs, [&] {
    for (int i = 0; i < 5; ++i) {
      renderAll();
      usleep(2000);
    }
    AUD_CHECK(engine.underflows == 0);
    a.unit->sleepNs = b.unit->sleepNs = 400 * kMs;
    const int64_t took = renderAll();
    // Half of the block and what the scheduler of a busy machine adds.
    AUD_CHECK(took < blockNs * 6 / 10);
    AUD_CHECK(a.left[0] == 0 && b.left[0] == 0);
    AUD_CHECK(healthy.left[0] == 0.5f);  // in the very same block
    // From the next block on nobody waits for them.
    const int64_t next = renderAll();
    AUD_CHECK(next < blockNs / 4);
    AUD_CHECK(healthy.left[0] == 0.5f);
    AUD_CHECK(engine.underflows == 4);
  });
}

AUD_TEST(a_plugin_that_is_too_slow_is_silent_and_holds_up_nothing) {
  Engine engine;
  NodeRig slow(engine), other(engine);
  slow.unit->spinNs = 15 * kMs;  // 0.7 of the block
  onAudioThread(static_cast<int64_t>(kFrames / kRate * 1e9), [&] {
    slow.render();
    other.render();
  });
  AUD_CHECK(slow.left[0] == 0);
  AUD_CHECK(slow.core->lateBlocks() == 1);
  slow.unit->spinNs = 0;
  AUD_CHECK(eventually([&] { return slow.core->idle(); }));
  engine.position += kFrames;
  slow.next();
  AUD_CHECK(slow.left[0] == 0.5f);
}

AUD_TEST(a_note_that_ends_while_the_plugin_is_away_does_not_hang) {
  Engine engine;
  NodeRig rig(engine);
  rig.ump(0x20903C64);
  rig.next();
  rig.unit->sleepNs = 100 * kMs;
  rig.next();
  rig.unit->take();
  rig.ump(0x20803C00, 5);
  rig.next();
  AUD_CHECK(engine.underflows == 2);
  AUD_CHECK(eventually([&] { return rig.core->idle(); }));
  rig.next();
  const auto heard = rig.unit->take();
  AUD_CHECK(heard.size() == 1 && heard[0].bytes[0] == 0x80 &&
            heard[0].bytes[1] == 0x3C && heard[0].offset == 0);
}

AUD_TEST(what_a_plugin_misses_while_it_loads_arrives_in_order) {
  Engine engine;
  NodeRig rig(engine, false);
  rig.events.push_back([] {
    const uint32_t range[2] = {0x40200000, 48u << 25};
    return aud_event_ump(range, 2, 0, 0);
  }());
  rig.ump(0x20B00003);
  rig.ump(0x20C00500);
  rig.next();
  // The transport stops meanwhile; the sound that was chosen stays chosen.
  type->vtable->reset(rig.node, AUD_RESET_STOP);
  rig.next();
  rig.makeReady();
  rig.ump(0x20903C64);
  rig.next();
  const auto heard = rig.unit->take();
  AUD_CHECK(heard.size() == 16 + 4 + 2 + 1);
  const uint8_t expected[][3] = {{0xB0, 101, 0}, {0xB0, 100, 0}, {0xB0, 6, 48},
                                 {0xB0, 38, 0},  {0xB0, 0, 3},   {0xC0, 5, 0},
                                 {0x90, 60, 100}};
  for (size_t i = 0; i < 7 && heard.size() == 23; ++i) {
    for (int b = 0; b < heard[16 + i].length; ++b) {
      AUD_CHECK(heard[16 + i].bytes[b] == expected[i][b]);
    }
  }
}

AUD_TEST(an_offline_render_waits_for_the_plugin) {
  Engine engine;
  NodeRig rig(engine);
  rig.unit->sleepNs = 100 * kMs;
  rig.next(AUD_PROCESS_OFFLINE);
  AUD_CHECK(rig.left[0] == 0.5f);
  AUD_CHECK(rig.core->lateBlocks() == 0);
}

AUD_TEST(the_bypass_fades_and_the_plugin_plays_on) {
  Engine engine;
  NodeRig rig(engine);
  rig.next();
  rig.events.push_back(aud_event_param(AUD_HOST_PARAM_BYPASS, 1, 0, 100));
  rig.next();
  AUD_CHECK(rig.left[99] == 0.5f);
  AUD_CHECK(rig.left[200] < 0.5f && rig.left[200] > 0);
  AUD_CHECK(rig.left[400] == 0);
  const int renders = rig.unit->renders;
  type->vtable->set_param(rig.node, AUD_HOST_PARAM_BYPASS, 0);
  rig.next();
  AUD_CHECK(rig.unit->renders == renders + 1);
  AUD_CHECK(rig.left[0] < 0.5f && rig.left[kFrames - 1] == 0.5f);
}

AUD_TEST(a_reset_ends_what_sounds) {
  Engine engine;
  NodeRig rig(engine);
  rig.ump(0x20903C64);
  rig.next();
  rig.unit->take();
  type->vtable->reset(rig.node, AUD_RESET_STOP);
  rig.next();
  const auto heard = rig.unit->take();
  AUD_CHECK(heard.size() == 17 && heard[0].bytes[0] == 0x80 &&
            heard[16].bytes[0] == 0xBF && heard[16].bytes[1] == 120);
}

AUD_TEST(a_render_that_fails_is_silent_and_reported) {
  Engine engine;
  NodeRig rig(engine);
  rig.unit->answer = Rendered::failed;
  rig.next();
  AUD_CHECK(rig.left[0] == 0 && engine.fails == 1);
  rig.unit->answer = Rendered::ok;
  rig.next();
  AUD_CHECK(rig.left[0] == 0.5f);
}

AUD_TEST(more_events_than_a_block_holds_are_counted) {
  Engine engine;
  NodeRig rig(engine);
  for (uint32_t i = 0; i < MidiBlock::kCapacity; ++i) rig.ump(0x20903C64);
  rig.ump(0x20803C00);  // the note off with no room comes a block later
  rig.next();
  AUD_CHECK(engine.dropped == 1);
  rig.unit->take();
  rig.next();
  const auto heard = rig.unit->take();
  AUD_CHECK(heard.size() == 1 && heard[0].bytes[0] == 0x80);
}

AUD_TEST(a_number_that_names_nothing_leaves_the_node_silent) {
  Engine engine;
  NodeRig rig(engine);
  AUD_CHECK(rig.attach(1) == AUD_OK);
  rig.next();
  AUD_CHECK(rig.left[0] == 0 && engine.underflows == 0);
  AUD_CHECK(rig.attach(rig.core->number()) == AUD_OK);
  rig.next();
  AUD_CHECK(rig.left[0] == 0.5f);
  AUD_CHECK(type->vtable->set_string(rig.node, 9, "1") ==
            AUD_ERROR_INVALID_ARGUMENT);
}

AUD_TEST(a_second_node_does_not_get_the_plugin) {
  Engine engine;
  NodeRig rig(engine), other(engine);
  AUD_CHECK(other.attach(rig.core->number()) == AUD_ERROR_STATE);
}

AUD_TEST(the_tail_is_the_one_of_the_plugin) {
  Engine engine;
  NodeRig rig(engine);
  rig.core->tailFrames = 4800;
  AUD_CHECK(type->vtable->get_tail(rig.node) == 4800);
  rig.attach(0);
  AUD_CHECK(type->vtable->get_tail(rig.node) == 0);
}
