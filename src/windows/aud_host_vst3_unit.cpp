// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_vst3_unit.hpp"

#include <algorithm>
#include <cstring>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace aud_host {

namespace {
// What a plugin is told, which nobody has set.
constexpr double kTempo = 120;

// How long after a block the next one may still come.
constexpr int64_t kIdleNs = 200'000'000;
}  // namespace

Vst3Unit::Buses::Buses(const std::vector<int32>& counts, uint32_t frames)
    : scratch(frames) {
  for (const int32 count : counts) {
    channels.emplace_back(size_t(count), scratch.data());
  }
  for (std::vector<float*>& bus : channels) {
    AudioBusBuffers buffers;
    buffers.numChannels = int32(bus.size());
    buffers.channelBuffers32 = bus.data();
    all.push_back(buffers);
  }
}

Vst3Unit::Vst3Unit(Setup setup)
    : setup_(std::move(setup)),
      inputs_(setup_.inputs, setup_.maxFrames),
      outputs_(setup_.outputs, setup_.maxFrames) {
  context_.state = ProcessContext::kSystemTimeValid |
                   ProcessContext::kContTimeValid |
                   ProcessContext::kProjectTimeMusicValid |
                   ProcessContext::kBarPositionValid |
                   ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
  context_.sampleRate = setup_.rate;
  context_.tempo = kTempo;
  context_.timeSigNumerator = 4;
  context_.timeSigDenominator = 4;
}

Rendered Vst3Unit::render(const Midi* midi, uint32_t count, uint32_t frames,
                          float* left, float* right) {
  changes_.clear();
  events_.clear();
  const uint32_t moved = setup_.edits->take(changes_, map_, frames);
  for (uint32_t i = 0; i < count; ++i) play(midi[i]);

  std::vector<float*>& main = outputs_.channels[0];
  const bool mono = main.size() == 1;
  main[0] = left;
  if (!mono) main[1] = right;
  // A plugin may leave a buffer as it was.
  std::fill_n(left, frames, 0.0f);
  std::fill_n(right, frames, 0.0f);
  process(frames);
  setup_.edits->settle(moved);
  renderedAt_ = nowNs();
  if (mono) std::memcpy(right, left, frames * sizeof(float));
  // One sample that is no number would silence every filter behind it.
  float check = 0;
  for (uint32_t i = 0; i < frames; ++i) check += (left[i] + right[i]) * 0;
  return check == 0 ? Rendered::ok : Rendered::failed;
}

bool Vst3Unit::alive() {
  if (nowNs() - renderedAt_ < kIdleNs) return true;
  changes_.clear();
  events_.clear();
  const uint32_t moved = setup_.edits->take(changes_, map_, 0);
  if (moved > 0) {
    process(0);
    setup_.edits->settle(moved);
  }
  return true;
}

void Vst3Unit::process(uint32_t frames) {
  answers_.clear();
  answered_.clear();
  // A plugin may write into its inputs, too.
  std::fill_n(inputs_.scratch.data(), frames, 0.0f);
  for (AudioBusBuffers& bus : inputs_.all) {
    bus.silenceFlags = (uint64{1} << std::min(bus.numChannels, 63)) - 1;
  }
  for (AudioBusBuffers& bus : outputs_.all) bus.silenceFlags = 0;
  context_.systemTime = nowNs();

  ProcessData data;
  data.processMode = kRealtime;
  data.symbolicSampleSize = kSample32;
  data.numSamples = int32(frames);
  // Without frames there are no buses: the plugin only takes its parameters.
  if (frames > 0) {
    data.numInputs = int32(inputs_.all.size());
    data.numOutputs = int32(outputs_.all.size());
    data.inputs = inputs_.all.data();
    data.outputs = outputs_.all.data();
  }
  data.inputParameterChanges = &changes_;
  data.outputParameterChanges = &answers_;
  data.inputEvents = &events_;
  data.outputEvents = &answered_;
  data.processContext = &context_;
  // Many plugins say that something failed while they are silent, so what they
  // answer says nothing; the sound does.
  setup_.processor->process(data);
  context_.continousTimeSamples += frames;
  tellNews();
}

// The last value of every parameter that the plugin moved.
void Vst3Unit::tellNews() {
  for (int32 i = 0; i < answers_.getParameterCount(); ++i) {
    IParamValueQueue* points = answers_.getParameterData(i);
    int32 offset = 0;
    double value = 0;
    if (points->getPoint(points->getPointCount() - 1, offset, value) ==
        kResultOk) {
      setup_.news->push({points->getParameterId(), value});
    }
  }
}

// ############################################################################
// MIDI

void Vst3Unit::play(const Midi& midi) {
  switch (midi.bytes[0] & 0xF0) {
    case 0x80:
      return addNote(midi, false);
    case 0x90:
      return addNote(midi, midi.bytes[2] > 0);
    case 0xA0:
      return addPressure(midi);
    case 0xB0:
      return control(midi, midi.bytes[1], midi.bytes[2] / 127.0);
    case 0xC0:
      return changeProgram(midi);
    case 0xD0:
      return control(midi, kAfterTouch, midi.bytes[1] / 127.0);
    case 0xE0:
      return control(midi, kPitchBend,
                     (midi.bytes[1] | midi.bytes[2] << 7) / 16383.0);
    default:
      return;
  }
}

namespace {
Event eventAt(const Midi& midi, uint16 type) {
  Event event{};
  event.sampleOffset = int32(midi.offset);
  event.flags = Event::kIsLive;
  event.type = type;
  return event;
}
}  // namespace

void Vst3Unit::addNote(const Midi& midi, bool on) {
  const auto channel = int16(midi.bytes[0] & 0xF);
  const auto pitch = int16(midi.bytes[1]);
  const float velocity = midi.bytes[2] / 127.0f;
  Event event = eventAt(midi, on ? Event::kNoteOnEvent : Event::kNoteOffEvent);
  if (on) {
    event.noteOn = {channel, pitch, 0, velocity, 0, -1};
  } else {
    event.noteOff = {channel, pitch, velocity, -1, 0};
  }
  events_.addEvent(event);
  sounding_.set(size_t(channel * 128 + pitch), on);
}

void Vst3Unit::addPressure(const Midi& midi) {
  Event event = eventAt(midi, Event::kPolyPressureEvent);
  event.polyPressure = {int16(midi.bytes[0] & 0xF), int16(midi.bytes[1]),
                        midi.bytes[2] / 127.0f, -1};
  events_.addEvent(event);
}

// VST3 has no controllers: the plugin named a parameter for each it follows.
void Vst3Unit::control(const Midi& midi, int32 controller, double value) {
  const int channel = midi.bytes[0] & 0xF;
  const ParamID id =
      map_ == nullptr ? MidiMap::kNone
                      : map_->params[size_t(channel)][size_t(controller)];
  if (id != MidiMap::kNone) {
    changes_.add(id, int32(midi.offset), value);
    setup_.news->push({id, value});
  } else if (controller == kCtrlAllNotesOff ||
             controller == kCtrlAllSoundsOff) {
    endNotes(midi.offset, channel);
  }
}

void Vst3Unit::changeProgram(const Midi& midi) {
  if (map_ == nullptr) return;
  const MidiMap::Program& program = map_->programs[midi.bytes[0] & 0xF];
  if (program.id == MidiMap::kNone || program.steps <= 0) return;
  const double value =
      double(std::min<int32>(midi.bytes[1], program.steps)) / program.steps;
  changes_.add(program.id, int32(midi.offset), value);
  setup_.news->push({program.id, value});
}

void Vst3Unit::endNotes(uint32_t offset, int channel) {
  for (int pitch = 0; pitch < 128; ++pitch) {
    if (!sounding_.test(size_t(channel * 128 + pitch))) continue;
    Midi off;
    off.offset = offset;
    off.length = 3;
    off.bytes[0] = uint8_t(0x80 | channel);
    off.bytes[1] = uint8_t(pitch);
    addNote(off, false);
  }
}

}  // namespace aud_host
