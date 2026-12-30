// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// What a processor gets of a block: a processor that is none writes it down.

#include <functional>
#include <map>

#include "aud_host_vst3_rig.hpp"
#include "aud_host_vst3_unit.hpp"

using namespace aud_test;
using namespace aud_host;
using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

class Recorder
    : public U::ImplementsNonDestroyable<U::Directly<IAudioProcessor>> {
 public:
  std::vector<Event> events;
  std::map<ParamID, std::vector<std::pair<int32, double>>> points;
  std::function<void(ProcessData&)> then;
  ProcessContext context{};
  int calls = 0;

  tresult PLUGIN_API process(ProcessData& data) override {
    calls += 1;
    context = *data.processContext;
    Event event;
    for (int32 i = 0; data.inputEvents->getEvent(i, event) == kResultOk; ++i) {
      events.push_back(event);
    }
    for (int32 i = 0; i < data.inputParameterChanges->getParameterCount();
         ++i) {
      IParamValueQueue* queue = data.inputParameterChanges->getParameterData(i);
      for (int32 p = 0; p < queue->getPointCount(); ++p) {
        int32 offset = 0;
        double value = 0;
        queue->getPoint(p, offset, value);
        points[queue->getParameterId()].push_back({offset, value});
      }
    }
    if (then) then(data);
    return kResultFalse;  // as many plugins say that are silent
  }

  tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32,
                                        SpeakerArrangement*, int32) override {
    return kResultOk;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection, int32,
                                       SpeakerArrangement&) override {
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32) override { return kResultOk; }
  uint32 PLUGIN_API getLatencySamples() override { return 0; }
  tresult PLUGIN_API setupProcessing(ProcessSetup&) override {
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
  uint32 PLUGIN_API getTailSamples() override { return 0; }
};

struct UnitRig {
  Recorder recorder;
  std::shared_ptr<EditBox> edits = std::make_shared<EditBox>();
  std::shared_ptr<EditRing> news = std::make_shared<EditRing>();
  std::unique_ptr<Vst3Unit> unit;
  std::vector<float> left = std::vector<float>(64, 9);
  std::vector<float> right = std::vector<float>(64, 9);

  explicit UnitRig(std::vector<int32> outputs = {2},
                   std::vector<int32> inputs = {}) {
    unit = std::make_unique<Vst3Unit>(
        Vst3Unit::Setup{&recorder, edits, news, std::move(inputs),
                        std::move(outputs), 48000, 64, {}});
  }
  Rendered render(std::vector<Midi> midi = {}) {
    recorder.events.clear();
    recorder.points.clear();
    return unit->render(midi.data(), uint32_t(midi.size()), 64, left.data(),
                        right.data());
  }
  std::vector<ParamEdit> told() {
    std::vector<ParamEdit> all;
    ParamEdit edit;
    while (news->pop(&edit)) all.push_back(edit);
    return all;
  }
};

Midi midi(uint32_t offset, uint8_t status, uint8_t a, uint8_t b = 0) {
  Midi message;
  message.offset = offset;
  message.length = 3;
  message.bytes[0] = status;
  message.bytes[1] = a;
  message.bytes[2] = b;
  return message;
}

}  // namespace

AUD_TEST(notes_become_events_at_their_frames) {
  UnitRig rig;
  rig.render({midi(3, 0x91, 60, 127), midi(5, 0xA1, 60, 127),
              midi(9, 0x81, 60, 0), midi(9, 0x92, 61, 0)});
  const auto& events = rig.recorder.events;
  AUD_CHECK(events.size() == 4);
  AUD_CHECK(events[0].type == Event::kNoteOnEvent);
  AUD_CHECK(events[0].sampleOffset == 3 && events[0].noteOn.channel == 1);
  AUD_CHECK(events[0].noteOn.pitch == 60 && events[0].noteOn.velocity == 1);
  AUD_CHECK(events[0].noteOn.noteId == -1);
  AUD_CHECK(events[1].type == Event::kPolyPressureEvent);
  AUD_CHECK(events[1].polyPressure.pressure == 1);
  AUD_CHECK(events[2].type == Event::kNoteOffEvent);
  AUD_CHECK(events[2].noteOff.pitch == 60);
  // A note without force ends one.
  AUD_CHECK(events[3].type == Event::kNoteOffEvent);
  AUD_CHECK(events[3].noteOff.channel == 2);
}

AUD_TEST(controllers_become_the_parameters_the_plugin_names) {
  UnitRig rig;
  // Without a map there are none.
  rig.render({midi(0, 0xB0, 1, 127), midi(0, 0xC0, 3)});
  AUD_CHECK(rig.recorder.points.empty() && rig.told().empty());

  auto map = std::make_shared<MidiMap>();
  map->params[2][1] = 10;
  map->params[2][kAfterTouch] = 11;
  map->params[2][kPitchBend] = 12;
  map->programs[2] = {13, 4};
  rig.edits->setMap(map);
  rig.render({midi(1, 0xB2, 1, 127), midi(2, 0xB2, 1, 0), midi(3, 0xD2, 127),
              midi(4, 0xE2, 0x7F, 0x7F), midi(5, 0xC2, 2), midi(6, 0xC2, 99),
              midi(7, 0xB3, 1, 127), midi(8, 0xF8, 0)});
  auto& points = rig.recorder.points;
  AUD_CHECK(points.size() == 4);
  AUD_CHECK((points[10] ==
             std::vector<std::pair<int32, double>>{{1, 1.0}, {2, 0.0}}));
  AUD_CHECK((points[11] == std::vector<std::pair<int32, double>>{{3, 1.0}}));
  AUD_CHECK((points[12] == std::vector<std::pair<int32, double>>{{4, 1.0}}));
  AUD_CHECK((points[13] ==
             std::vector<std::pair<int32, double>>{{5, 0.5}, {6, 1.0}}));
  // The controller of the plugin hears of them, too.
  AUD_CHECK(rig.told().size() == 6);
  // Another map counts from the next block on.
  rig.edits->setMap(std::make_shared<MidiMap>());
  rig.render({midi(1, 0xB2, 1, 127)});
  AUD_CHECK(rig.recorder.points.empty());
}

AUD_TEST(all_notes_off_ends_the_notes_of_its_channel) {
  for (const uint8_t controller : {uint8_t(120), uint8_t(123)}) {
    UnitRig rig;
    rig.render({midi(0, 0x90, 60, 1), midi(0, 0x90, 64, 1),
                midi(0, 0x91, 67, 1), midi(1, 0x80, 64, 0)});
    rig.render({midi(5, 0xB0, controller, 0)});
    AUD_CHECK(rig.recorder.events.size() == 1);
    AUD_CHECK(rig.recorder.events[0].noteOff.pitch == 60);
    AUD_CHECK(rig.recorder.events[0].sampleOffset == 5);
    rig.render({midi(5, 0xB0, controller, 0)});
    AUD_CHECK(rig.recorder.events.empty());
  }
}

AUD_TEST(only_the_first_output_is_heard) {
  const auto fill = [](ProcessData& data) {
    AUD_CHECK(data.numOutputs == 3 && data.numInputs == 1);
    for (int32 b = 0; b < data.numOutputs; ++b) {
      for (int32 c = 0; c < data.outputs[b].numChannels; ++c) {
        for (int32 i = 0; i < data.numSamples; ++i) {
          data.outputs[b].channelBuffers32[c][i] = float(b * 10 + c + 1);
        }
      }
    }
    // An input is silent, and says so, whatever was written there before.
    AUD_CHECK(data.inputs[0].silenceFlags == 3);
    for (int32 i = 0; i < data.numSamples; ++i) {
      AUD_CHECK(data.inputs[0].channelBuffers32[1][i] == 0);
      data.inputs[0].channelBuffers32[1][i] = 5;
    }
  };
  UnitRig rig({6, 2, 0}, {2});
  rig.recorder.then = fill;
  for (int i = 0; i < 2; ++i) {
    AUD_CHECK(rig.render() == Rendered::ok);
    AUD_CHECK(rig.left[63] == 1 && rig.right[63] == 2);
  }
  UnitRig mono({1, 2, 2}, {2});
  mono.recorder.then = fill;
  AUD_CHECK(mono.render() == Rendered::ok);
  AUD_CHECK(mono.left[63] == 1 && mono.right[63] == 1);
}

AUD_TEST(a_buffer_the_plugin_leaves_is_silent) {
  UnitRig rig;
  AUD_CHECK(rig.render() == Rendered::ok);
  AUD_CHECK(rig.left[0] == 0 && rig.right[63] == 0);
}

AUD_TEST(a_sample_that_is_no_number_fails_the_block) {
  for (const float wrong : {NAN, INFINITY}) {
    UnitRig rig;
    rig.recorder.then = [=](ProcessData& data) {
      data.outputs[0].channelBuffers32[1][40] = wrong;
    };
    AUD_CHECK(rig.render() == Rendered::failed);
  }
}

AUD_TEST(the_time_goes_on_and_nothing_plays) {
  UnitRig rig;
  rig.render();
  rig.render();
  const ProcessContext& context = rig.recorder.context;
  AUD_CHECK(context.continousTimeSamples == 64 && context.tempo == 120);
  AUD_CHECK((context.state & ProcessContext::kPlaying) == 0);
}

AUD_TEST(edits_keep_their_order_and_find_a_place) {
  UnitRig rig;
  for (int i = 0; i < 40; ++i) rig.edits->push({1, i / 100.0});
  rig.edits->push({2, 1});
  AUD_CHECK(!rig.edits->settled());
  rig.render();
  // A parameter has 32 points in a block, each at a frame of its own; the
  // others wait, with all that came after them.
  auto points = rig.recorder.points;
  AUD_CHECK(points.size() == 1 && points[1].size() == 32);
  AUD_CHECK(points[1][31] == std::make_pair(int32(31), 0.31));
  AUD_CHECK(!rig.edits->settled());
  rig.render();
  points = rig.recorder.points;
  AUD_CHECK(points[1].size() == 8 && points[1][7].second == 0.39);
  AUD_CHECK(points[2].size() == 1);
  AUD_CHECK(rig.edits->settled());

  // More parameters than a block has room for.
  for (ParamID id = 0; id < 300; ++id) rig.edits->push({id, 1});
  rig.render();
  AUD_CHECK(rig.recorder.points.size() == 256 && !rig.edits->settled());
  rig.render();
  AUD_CHECK(rig.recorder.points.size() == 44 && rig.edits->settled());
}

AUD_TEST(edits_arrive_while_nobody_renders) {
  UnitRig rig;
  AUD_CHECK(rig.unit->alive() && rig.recorder.calls == 0);
  rig.edits->push({1, 0.5});
  rig.recorder.then = [](ProcessData& data) {
    AUD_CHECK(data.numSamples == 0 && data.numOutputs == 0);
  };
  AUD_CHECK(rig.unit->alive() && rig.recorder.calls == 1);
  AUD_CHECK(rig.recorder.points[1].size() == 1 && rig.edits->settled());
  // While somebody does, the next block takes them.
  rig.recorder.then = nullptr;
  rig.render();
  rig.edits->push({1, 0.6});
  AUD_CHECK(rig.unit->alive() && rig.recorder.calls == 2);
  AUD_CHECK(!rig.edits->settled());
}

AUD_TEST(what_the_plugin_moves_is_told_with_its_last_value) {
  UnitRig rig;
  rig.recorder.then = [](ProcessData& data) {
    int32 index = 0;
    for (const ParamID id : {ParamID(5), ParamID(6), ParamID(5)}) {
      data.outputParameterChanges->addParameterData(id, index)
          ->addPoint(0, index + id / 10.0, index);
    }
    // One without a value says nothing.
    data.outputParameterChanges->addParameterData(7, index);
  };
  rig.render();
  const auto told = rig.told();
  AUD_CHECK(told.size() == 2);
  AUD_CHECK(told[0].id == 5 && told[0].value == 0.5);
  AUD_CHECK(told[1].id == 6 && told[1].value == 1.6);
}

AUD_TEST(a_full_ring_loses_the_newest) {
  EditRing ring;
  for (ParamID id = 0; id < 2000; ++id) ring.push({id, 0});
  ParamEdit edit;
  ParamID next = 0;
  while (ring.pop(&edit)) AUD_CHECK(edit.id == next++);
  AUD_CHECK(next == 1024 && ring.empty());
  ring.push({7, 0});
  AUD_CHECK(!ring.empty() && ring.pop(&edit) && edit.id == 7);
}
