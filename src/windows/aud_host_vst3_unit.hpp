// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The render call of a VST3 plugin: MIDI becomes the events and the parameter
// changes of VST3, and the first output of the plugin the two channels of the
// host. The plugin plays by itself: it hears of a tempo, but of no transport.

#ifndef AUD_HOST_VST3_UNIT_HPP
#define AUD_HOST_VST3_UNIT_HPP

#include <bitset>
#include <future>
#include <memory>
#include <vector>

#include "aud_host_core.hpp"
#include "aud_host_vst3_params.hpp"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/vst/hosting/eventlist.h"

namespace aud_host {

class Vst3Unit final : public Unit {
 public:
  struct Setup {
    Steinberg::IPtr<Steinberg::Vst::IAudioProcessor> processor;
    std::shared_ptr<EditBox> edits;
    std::shared_ptr<EditRing> news;
    // The channels of every audio bus.
    std::vector<int32> inputs;
    std::vector<int32> outputs;
    double rate = 0;
    uint32_t maxFrames = 0;
    // Kept once the unit is gone.
    std::promise<void> released;
  };

  explicit Vst3Unit(Setup setup);
  // The last reference to a plugin must not go on this thread.
  ~Vst3Unit() override {
    setup_.processor = nullptr;
    setup_.released.set_value();
  }

  Rendered render(const Midi* midi, uint32_t count, uint32_t frames,
                  float* left, float* right) override;
  // A plugin in this process is there as long as the process. What waits for
  // the processor goes to it on this way while nobody renders: a call without
  // frames, which VST3 allows but not every plugin has met while it plays.
  bool alive() override;

 private:
  // The buffers of the buses of one direction; all of them share `scratch`.
  struct Buses {
    Buses(const std::vector<int32>& channels, uint32_t frames);
    std::vector<float> scratch;
    std::vector<std::vector<float*>> channels;
    std::vector<Steinberg::Vst::AudioBusBuffers> all;
  };

  void play(const Midi& midi);
  void addNote(const Midi& midi, bool on);
  void addPressure(const Midi& midi);
  void control(const Midi& midi, int32 controller, double value);
  void changeProgram(const Midi& midi);
  void endNotes(uint32_t offset, int channel);
  void process(uint32_t frames);
  void tellNews();

  Setup setup_;
  Buses inputs_;
  Buses outputs_;
  std::shared_ptr<const MidiMap> map_;
  ParamBlock changes_;
  ParamBlock answers_;
  Steinberg::Vst::EventList events_{int32(MidiBlock::kCapacity) * 2};
  Steinberg::Vst::EventList answered_{int32(MidiBlock::kCapacity)};
  Steinberg::Vst::ProcessContext context_{};
  int64_t renderedAt_ = 0;
  std::bitset<16 * 128> sounding_;
};

}  // namespace aud_host

#endif  // AUD_HOST_VST3_UNIT_HPP
