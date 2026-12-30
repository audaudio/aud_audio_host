// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A VST3 module made to be hosted by a test. It has three plugins:
//
// - "Test Unit", an instrument whose processor and controller are two objects:
//   a sine per note, 64 frames late as its latency says, and a fault per note
//   number. Note 2 sleeps two seconds inside the render, note 4 swaps the
//   parameter list for one of three parameters and back, note 5 stops
//   everything but the render for 3 s, or 12 s at full velocity, note 6 has it
//   64 frames later from then on, and note 7 names another parameter for
//   controller 7. 130 parameters in 13 groups: it moves the first by itself
//   every second, the second is the level and follows controller 7, the third
//   the share of a block that every render takes, the last presses the button
//   of the surface. A state of 3 MB with the presses of that button in front.
// - "Test Mono", an instrument in one object with one channel and no surface.
// - "Test Effect", which is no instrument.

#include <array>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "aud_host_windows.hpp"
#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

const FUID kUnitId(0x41554454, 0x45535431, 0x00000000, 0x00000001);
const FUID kControlId(0x41554454, 0x45535431, 0x00000000, 0x00000002);
const FUID kMonoId(0x41554454, 0x45535431, 0x00000000, 0x00000003);
const FUID kEffectId(0x41554454, 0x45535431, 0x00000000, 0x00000004);

constexpr int kLatency = 64;
constexpr int kParams = 130;
constexpr int kStateBytes = 3 * 1024 * 1024;
constexpr ParamID kButton = kParams - 1;
// The processor tells the controller with it what a note asks for.
constexpr ParamID kCommand = 1000;
constexpr double kSwap = 0.25;
constexpr double kStick = 0.5;
constexpr double kStickLong = 0.75;
constexpr double kLater = 0.1;
constexpr double kRemap = 0.2;

double seconds() {
  LARGE_INTEGER count;
  LARGE_INTEGER frequency;
  QueryPerformanceCounter(&count);
  QueryPerformanceFrequency(&frequency);
  return double(count.QuadPart) / double(frequency.QuadPart);
}

// Until when whatever a host asks for hangs; the render goes on.
std::atomic<double> stuckUntil{0};
void stick() {
  const double left = stuckUntil - seconds();
  if (left > 0) Sleep(DWORD(left * 1000));
}

template <size_t N>
void copyText(char16_t (&out)[N], const std::string& text) {
  size_t i = 0;
  for (; i < text.size() && i + 1 < N; ++i) out[i] = char16_t(text[i]);
  out[i] = 0;
}

// ############################################################################
// The sound

struct Voice {
  int note = -1;
  double phase = 0;
  double step = 0;
  float gain = 0;  // follows target, so that a note does not click
  float target = 0;
};

struct Synth {
  std::array<Voice, 16> voices;
  std::array<float, kLatency * 2> delay{};
  int latency = kLatency;
  int delayAt = 0;
  double rate = 48000;
  float level = 0.5f;

  void on(int note, float velocity) {
    for (Voice& voice : voices) {
      if (voice.note >= 0) continue;
      voice = Voice();
      voice.note = note;
      voice.step = 2 * 3.14159265358979 * 440 *
                   std::pow(2.0, (note - 69) / 12.0) / rate;
      voice.target = velocity * 0.25f;
      return;
    }
  }

  void off(int note) {
    for (Voice& voice : voices) {
      if (voice.note == note) voice.target = 0;
    }
  }

  float next() {
    float sum = 0;
    for (Voice& voice : voices) {
      if (voice.note < 0) continue;
      voice.gain += (voice.target - voice.gain) * 0.01f;
      sum += float(std::sin(voice.phase)) * voice.gain;
      voice.phase += voice.step;
      if (voice.target == 0 && voice.gain < 0.00001f) voice.note = -1;
    }
    const float late = delay[size_t(delayAt)];
    delay[size_t(delayAt)] = sum * level;
    delayAt = (delayAt + 1) % latency;
    return late;
  }
};

// Every point of every parameter, in order.
template <typename Heard>
void eachPoint(IParameterChanges* changes, Heard heard) {
  if (changes == nullptr) return;
  for (int32 i = 0; i < changes->getParameterCount(); ++i) {
    IParamValueQueue* queue = changes->getParameterData(i);
    for (int32 p = 0; p < queue->getPointCount(); ++p) {
      int32 offset = 0;
      ParamValue value = 0;
      queue->getPoint(p, offset, value);
      heard(queue->getParameterId(), value);
    }
  }
}

// Renders `synth` into the channels of the first bus, every note at its frame.
template <typename Told>
void renderNotes(Synth& synth, ProcessData& data, Told told) {
  AudioBusBuffers& bus = data.outputs[0];
  int32 next = 0;
  const int32 count =
      data.inputEvents == nullptr ? 0 : data.inputEvents->getEventCount();
  for (int32 i = 0; i < data.numSamples; ++i) {
    Event event{};
    while (next < count && data.inputEvents->getEvent(next, event) ==
                               kResultOk && event.sampleOffset <= i) {
      next += 1;
      if (event.type == Event::kNoteOnEvent) {
        told(event.noteOn.pitch, event.noteOn.velocity);
      } else if (event.type == Event::kNoteOffEvent) {
        synth.off(event.noteOff.pitch);
      }
    }
    const float sample = synth.next();
    for (int32 c = 0; c < bus.numChannels; ++c) {
      bus.channelBuffers32[c][i] = sample;
    }
  }
}

void describeBus(MediaType type, BusDirection dir, int32 channels,
                 BusInfo& bus) {
  bus.mediaType = type;
  bus.direction = dir;
  bus.channelCount = channels;
  copyText(bus.name, type == kAudio ? "Out" : "In");
  bus.busType = kMain;
  bus.flags = BusInfo::kDefaultActive;
}

// ############################################################################
// Test Unit: the processor

class Processor
    : public U::Implements<
          U::Directly<IComponent, IAudioProcessor, IConnectionPoint>,
          U::Indirectly<IPluginBase>> {
 public:
  tresult PLUGIN_API initialize(FUnknown* host) override {
    return host == nullptr ? kResultFalse : kResultOk;
  }
  tresult PLUGIN_API terminate() override { return kResultOk; }

  tresult PLUGIN_API getControllerClassId(TUID id) override {
    kControlId.toTUID(id);
    return kResultOk;
  }
  tresult PLUGIN_API setIoMode(IoMode) override { return kNotImplemented; }
  int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) override {
    return type == kAudio ? (dir == kOutput ? 2 : 0) : (dir == kInput ? 1 : 0);
  }
  tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index,
                                BusInfo& bus) override {
    if (index >= getBusCount(type, dir)) return kInvalidArgument;
    describeBus(type, dir, type == kAudio ? 2 : 16, bus);
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(RoutingInfo&, RoutingInfo&) override {
    return kNotImplemented;
  }
  tresult PLUGIN_API activateBus(MediaType, BusDirection, int32,
                                 TBool) override {
    return kResultOk;
  }
  tresult PLUGIN_API setActive(TBool on) override {
    const float level = synth_.level;
    if (on) synth_ = Synth();
    synth_.latency = latency_;
    synth_.level = level;
    synth_.rate = rate_;
    return kResultOk;
  }

  tresult PLUGIN_API setState(IBStream* stream) override {
    stick();
    int64 presses = 0;
    int32 got = 0;
    std::vector<char> rest(kStateBytes - 8);
    stream->read(&presses, 8, &got);
    if (got != 8) return kResultFalse;
    stream->read(rest.data(), int32(rest.size()), &got);
    if (got != int32(rest.size())) return kResultFalse;
    presses_ = presses;
    return kResultOk;
  }
  tresult PLUGIN_API getState(IBStream* stream) override {
    stick();
    std::vector<uint8_t> bytes(kStateBytes);
    for (int i = 8; i < kStateBytes; ++i) bytes[size_t(i)] = uint8_t(i * 31);
    const int64 presses = presses_;
    std::memcpy(bytes.data(), &presses, 8);
    return stream->write(bytes.data(), kStateBytes);
  }

  tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32 ins,
                                        SpeakerArrangement* outs,
                                        int32 count) override {
    return ins == 0 && count == 2 && outs[0] == SpeakerArr::kStereo
               ? kResultTrue
               : kResultFalse;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection dir, int32 index,
                                       SpeakerArrangement& out) override {
    if (dir != kOutput || index > 1) return kInvalidArgument;
    out = SpeakerArr::kStereo;
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 size) override {
    return size == kSample32 ? kResultTrue : kResultFalse;
  }
  uint32 PLUGIN_API getLatencySamples() override { return uint32(latency_); }
  tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
    rate_ = setup.sampleRate;
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kNotImplemented; }
  uint32 PLUGIN_API getTailSamples() override { return uint32(rate_ / 10); }

  tresult PLUGIN_API process(ProcessData& data) override {
    eachPoint(data.inputParameterChanges, [this](ParamID id, double value) {
      if (id == 1) synth_.level = float(value);
      if (id == 2) busy_ = value;
      if (id == kButton && value >= 1) presses_ += 1;
    });
    if (data.numSamples == 0) return kResultOk;
    const double end = seconds() + data.numSamples / rate_ * busy_;
    renderNotes(synth_, data, [&](int note, float velocity) {
      if (note == 2) return Sleep(2000);
      if (note == 4) return tell(data, kSwap);
      if (note == 6) latency_ += kLatency;
      if (note == 6) return tell(data, kLater);
      if (note == 7) return tell(data, kRemap);
      if (note == 5) return tell(data, velocity < 1 ? kStick : kStickLong);
      synth_.on(note, velocity);
    });
    while (seconds() < end) {
    }
    return kResultOk;
  }

  tresult PLUGIN_API connect(IConnectionPoint*) override { return kResultOk; }
  tresult PLUGIN_API disconnect(IConnectionPoint*) override {
    return kResultOk;
  }
  tresult PLUGIN_API notify(IMessage*) override { return kResultFalse; }

 private:
  static void tell(ProcessData& data, double command) {
    int32 index = 0;
    IParamValueQueue* queue =
        data.outputParameterChanges->addParameterData(kCommand, index);
    if (queue != nullptr) queue->addPoint(0, command, index);
  }

  Synth synth_;
  double rate_ = 48000;
  double busy_ = 0;
  std::atomic<int> latency_{kLatency};
  std::atomic<int64> presses_{0};
};

// ############################################################################
// Test Unit: the surface, one button

class Controller;
void press(Controller* controller);
int64 pressesOf(Controller* controller);

class View : public U::Implements<
                 U::Directly<IPlugView, IPlugViewContentScaleSupport>> {
 public:
  explicit View(Controller* controller) : controller_(controller) {}

  tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override {
    return std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue
                                                     : kResultFalse;
  }
  tresult PLUGIN_API attached(void* parent, FIDString) override {
    WNDCLASSW type{};
    type.lpfnWndProc = &View::handle;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"aud.test.view";
    RegisterClassW(&type);
    window_ = CreateWindowExW(0, type.lpszClassName, L"", WS_CHILD | WS_VISIBLE,
                              0, 0, size_.getWidth(), size_.getHeight(),
                              static_cast<HWND>(parent), nullptr,
                              type.hInstance, this);
    if (window_ == nullptr) return kResultFalse;
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    button_ = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE, 0, 0,
                              size_.getWidth(), size_.getHeight(), window_,
                              nullptr, type.hInstance, nullptr);
    label();
    return kResultOk;
  }
  tresult PLUGIN_API removed() override {
    DestroyWindow(window_);
    window_ = nullptr;
    return kResultOk;
  }
  tresult PLUGIN_API onWheel(float) override { return kResultFalse; }
  tresult PLUGIN_API onKeyDown(char16, int16, int16) override {
    return kResultFalse;
  }
  tresult PLUGIN_API onKeyUp(char16, int16, int16) override {
    return kResultFalse;
  }
  tresult PLUGIN_API getSize(ViewRect* size) override {
    *size = size_;
    return kResultOk;
  }
  tresult PLUGIN_API onSize(ViewRect* size) override {
    size_ = *size;
    if (window_ == nullptr) return kResultOk;
    MoveWindow(window_, 0, 0, size_.getWidth(), size_.getHeight(), TRUE);
    MoveWindow(button_, 0, 0, size_.getWidth(), size_.getHeight(), TRUE);
    return kResultOk;
  }
  tresult PLUGIN_API onFocus(TBool) override { return kResultOk; }
  tresult PLUGIN_API setFrame(IPlugFrame* frame) override {
    frame_ = frame;
    return kResultOk;
  }
  tresult PLUGIN_API canResize() override { return kResultTrue; }
  tresult PLUGIN_API checkSizeConstraint(ViewRect* size) override {
    size->right = std::max(size->right, size->left + 200);
    size->bottom = std::max(size->bottom, size->top + 80);
    return kResultTrue;
  }
  tresult PLUGIN_API setContentScaleFactor(ScaleFactor factor) override {
    ViewRect size(0, 0, int32(320 * factor), int32(120 * factor));
    if (window_ != nullptr && frame_ != nullptr) {
      frame_->resizeView(this, &size);
    }
    size_ = size;
    return kResultOk;
  }

 private:
  static LRESULT CALLBACK handle(HWND window, UINT message, WPARAM w,
                                 LPARAM l) {
    auto* view =
        reinterpret_cast<View*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_COMMAND && view != nullptr) {
      press(view->controller_);
      view->label();
    }
    return DefWindowProcW(window, message, w, l);
  }

  void label() {
    const auto text =
        L"Presses: " + std::to_wstring(pressesOf(controller_));
    SetWindowTextW(button_, text.c_str());
  }

  Controller* const controller_;
  IPlugFrame* frame_ = nullptr;
  ViewRect size_{0, 0, 320, 120};
  HWND window_ = nullptr;
  HWND button_ = nullptr;
};

// ############################################################################
// Test Unit: the controller

class Controller
    : public U::Implements<
          U::Directly<IEditController, IMidiMapping, IConnectionPoint>,
          U::Indirectly<IPluginBase>> {
 public:
  tresult PLUGIN_API initialize(FUnknown*) override {
    values_[1] = 0.5;
    // The parameter it moves by itself, as an LFO of a real one does.
    timer_ = SetTimer(nullptr, 0, 1000, &Controller::move);
    all()[timer_] = this;
    return kResultOk;
  }
  tresult PLUGIN_API terminate() override {
    KillTimer(nullptr, timer_);
    all().erase(timer_);
    handler_ = nullptr;
    return kResultOk;
  }

  tresult PLUGIN_API setComponentState(IBStream* state) override {
    int64 presses = 0;
    int32 got = 0;
    state->read(&presses, 8, &got);
    if (got != 8) return kResultFalse;
    presses_ = presses;
    return kResultOk;
  }
  tresult PLUGIN_API setState(IBStream*) override { return kResultOk; }
  tresult PLUGIN_API getState(IBStream*) override { return kResultOk; }

  // The hidden one comes last.
  int32 PLUGIN_API getParameterCount() override {
    return (swapped_ ? 3 : kParams) + 1;
  }
  tresult PLUGIN_API getParameterInfo(int32 index,
                                      ParameterInfo& info) override {
    if (index < 0 || index >= getParameterCount()) return kInvalidArgument;
    info = ParameterInfo();
    info.flags = ParameterInfo::kCanAutomate;
    info.id = ParamID(index);
    if (index == getParameterCount() - 1) {
      info.id = kCommand;
      info.flags = ParameterInfo::kIsHidden | ParameterInfo::kIsReadOnly;
      copyText(info.title, "Command");
    } else if (swapped_) {
      copyText(info.title, "Other " + std::to_string(index + 1));
    } else {
      copyText(info.title, "Group " + std::to_string(index / 10 + 1) +
                               " value " + std::to_string(index % 10 + 1));
      copyText(info.units, "%");
      // The fourth of every group is a switch, the fifth has three places.
      info.stepCount = index % 10 == 3 ? 1 : index % 10 == 4 ? 2 : 0;
    }
    return kResultOk;
  }
  tresult PLUGIN_API getParamStringByValue(ParamID, ParamValue value,
                                           String128 text) override {
    stick();
    char out[32];
    if (swapped_) {
      std::snprintf(out, sizeof(out), "%g", value * 10);
    } else {
      std::snprintf(out, sizeof(out), "%.0f %%", value * 100);
    }
    copyText(*reinterpret_cast<char16_t(*)[128]>(text), out);
    return kResultOk;
  }
  tresult PLUGIN_API getParamValueByString(ParamID, TChar*,
                                           ParamValue&) override {
    return kNotImplemented;
  }
  ParamValue PLUGIN_API normalizedParamToPlain(ParamID,
                                               ParamValue value) override {
    return value;
  }
  ParamValue PLUGIN_API plainParamToNormalized(ParamID,
                                               ParamValue value) override {
    return value;
  }
  ParamValue PLUGIN_API getParamNormalized(ParamID id) override {
    return id < values_.size() ? values_[id] : 0;
  }
  tresult PLUGIN_API setParamNormalized(ParamID id, ParamValue value) override {
    if (id == kCommand) {
      command(value);
      return kResultOk;
    }
    if (id >= values_.size()) return kInvalidArgument;
    values_[id] = value;
    if (swapped_ && id == 0) {
      // The second follows the first, so that a host hears of a change.
      values_[1] = value;
      handler_->performEdit(1, value);
    }
    if (!swapped_ && id == kButton && value >= 1) comeUp();
    return kResultOk;
  }
  tresult PLUGIN_API setComponentHandler(IComponentHandler* handler) override {
    handler_ = handler;
    return kResultOk;
  }
  IPlugView* PLUGIN_API createView(FIDString name) override {
    return std::strcmp(name, ViewType::kEditor) == 0 ? new View(this)
                                                     : nullptr;
  }

  tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16,
                                                 CtrlNumber controller,
                                                 ParamID& id) override {
    if (bus != 0 || controller != kCtrlVolume) return kResultFalse;
    id = mapped_;
    return kResultTrue;
  }

  tresult PLUGIN_API connect(IConnectionPoint*) override { return kResultOk; }
  tresult PLUGIN_API disconnect(IConnectionPoint*) override {
    return kResultOk;
  }
  tresult PLUGIN_API notify(IMessage*) override { return kResultFalse; }

  // The person presses the button of the surface.
  void press() {
    handler_->beginEdit(kButton);
    handler_->performEdit(kButton, 1);
    comeUp();
    handler_->endEdit(kButton);
  }
  int64 presses() const { return presses_; }

 private:
  static std::map<UINT_PTR, Controller*>& all() {
    static std::map<UINT_PTR, Controller*> all;
    return all;
  }

  static void CALLBACK move(HWND, UINT, UINT_PTR timer, DWORD) {
    const auto it = all().find(timer);
    if (it == all().end() || it->second->swapped_) return;
    Controller* self = it->second;
    if (self->handler_ == nullptr) return;
    double& first = self->values_[0];
    first = first >= 1 ? 0 : std::min(1.0, first + 0.1);
    self->handler_->performEdit(0, first);
  }

  // The button was pressed and comes up again.
  void comeUp() {
    presses_ += 1;
    values_[kButton] = 0;
    handler_->performEdit(kButton, 0);
    if (auto second = U::cast<IComponentHandler2>(handler_)) {
      second->setDirty(true);
    }
  }

  void command(double value) {
    if (value == kSwap) {
      swapped_ = !swapped_;
      handler_->restartComponent(kParamTitlesChanged | kParamValuesChanged);
    } else if (value == kLater) {
      handler_->restartComponent(kLatencyChanged);
    } else if (value == kRemap) {
      mapped_ = 8;
      handler_->restartComponent(kMidiCCAssignmentChanged);
    } else if (value >= kStick) {
      stuckUntil = seconds() + (value == kStickLong ? 12 : 3);
      stick();
    }
  }

  std::array<double, kParams> values_{};
  bool swapped_ = false;
  ParamID mapped_ = 1;
  int64 presses_ = 0;
  UINT_PTR timer_ = 0;
  IPtr<IComponentHandler> handler_;
};

void press(Controller* controller) { controller->press(); }
int64 pressesOf(Controller* controller) { return controller->presses(); }

// ############################################################################
// Test Mono: everything in one object

class Mono : public U::Implements<
                 U::Directly<IComponent, IAudioProcessor, IEditController>> {
 public:
  tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
  tresult PLUGIN_API terminate() override { return kResultOk; }
  tresult PLUGIN_API getControllerClassId(TUID) override {
    return kNotImplemented;
  }
  tresult PLUGIN_API setIoMode(IoMode) override { return kNotImplemented; }
  int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) override {
    return (type == kAudio) == (dir == kOutput) ? 1 : 0;
  }
  tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index,
                                BusInfo& bus) override {
    if (index >= getBusCount(type, dir)) return kInvalidArgument;
    describeBus(type, dir, 1, bus);
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(RoutingInfo&, RoutingInfo&) override {
    return kNotImplemented;
  }
  tresult PLUGIN_API activateBus(MediaType, BusDirection, int32,
                                 TBool) override {
    return kResultOk;
  }
  tresult PLUGIN_API setActive(TBool) override { return kResultOk; }
  // For both sides at once, as in every plugin of one object.
  tresult PLUGIN_API setState(IBStream* stream) override {
    float level = 0;
    int32 got = 0;
    stream->read(&level, 4, &got);
    if (got != 4) return kResultFalse;
    synth_.level = level;
    return kResultOk;
  }
  tresult PLUGIN_API getState(IBStream* stream) override {
    return stream->write(&synth_.level, 4);
  }
  tresult PLUGIN_API setComponentState(IBStream*) override {
    return kNotImplemented;
  }

  tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32,
                                        SpeakerArrangement*, int32) override {
    return kResultFalse;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection, int32,
                                       SpeakerArrangement& out) override {
    out = SpeakerArr::kMono;
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 size) override {
    return size == kSample32 ? kResultTrue : kResultFalse;
  }
  uint32 PLUGIN_API getLatencySamples() override { return 0; }
  // Too slow for a rate it cannot keep up with.
  tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
    synth_.rate = setup.sampleRate;
    return setup.sampleRate <= 96000 ? kResultOk : kResultFalse;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
  uint32 PLUGIN_API getTailSamples() override { return kInfiniteTail; }
  tresult PLUGIN_API process(ProcessData& data) override {
    eachPoint(data.inputParameterChanges, [this](ParamID, double value) {
      synth_.level = float(value);
    });
    if (data.numSamples == 0) return kResultOk;
    renderNotes(synth_, data, [&](int note, float velocity) {
      synth_.on(note, velocity);
    });
    return kResultOk;
  }

  int32 PLUGIN_API getParameterCount() override { return 1; }
  tresult PLUGIN_API getParameterInfo(int32, ParameterInfo& info) override {
    info = ParameterInfo();
    info.id = 7;
    info.flags = ParameterInfo::kCanAutomate;
    copyText(info.title, "Level");
    return kResultOk;
  }
  // Words nothing.
  tresult PLUGIN_API getParamStringByValue(ParamID, ParamValue,
                                           String128) override {
    return kNotImplemented;
  }
  tresult PLUGIN_API getParamValueByString(ParamID, TChar*,
                                           ParamValue&) override {
    return kNotImplemented;
  }
  ParamValue PLUGIN_API normalizedParamToPlain(ParamID,
                                               ParamValue value) override {
    return value * 100;
  }
  ParamValue PLUGIN_API plainParamToNormalized(ParamID,
                                               ParamValue value) override {
    return value / 100;
  }
  ParamValue PLUGIN_API getParamNormalized(ParamID) override {
    return synth_.level;
  }
  tresult PLUGIN_API setParamNormalized(ParamID, ParamValue) override {
    return kResultOk;
  }
  tresult PLUGIN_API setComponentHandler(IComponentHandler*) override {
    return kResultOk;
  }
  IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }

 private:
  Synth synth_;
};

// ############################################################################

class Factory
    : public U::ImplementsNonDestroyable<U::Directly<IPluginFactory3>,
                                         U::Indirectly<IPluginFactory,
                                                       IPluginFactory2>> {
 public:
  tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override {
    *info = PFactoryInfo("audaudio", "", "", PFactoryInfo::kUnicode);
    return kResultOk;
  }
  int32 PLUGIN_API countClasses() override { return 4; }
  tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override {
    PClassInfo2 more;
    if (getClassInfo2(index, &more) != kResultOk) return kInvalidArgument;
    *info = PClassInfo(more.cid, more.cardinality, more.category, more.name);
    return kResultOk;
  }
  tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override {
    const auto make = [&](const FUID& id, const char* category,
                          const char* name, const char* sub) {
      TUID cid;
      id.toTUID(cid);
      *info = PClassInfo2(cid, PClassInfo::kManyInstances, category, name, 0,
                          sub, "", "1.2.3", kVstVersionString);
      return kResultOk;
    };
    switch (index) {
      case 0:
        return make(kUnitId, kVstAudioEffectClass, "Test Unit",
                    "Instrument|Synth");
      case 1:
        return make(kControlId, kVstComponentControllerClass, "Test Unit", "");
      case 2:
        return make(kMonoId, kVstAudioEffectClass, "Test Mono",
                    "Instrument|Mono");
      case 3:
        return make(kEffectId, kVstAudioEffectClass, "Test Effect", "Fx");
      default:
        return kInvalidArgument;
    }
  }
  tresult PLUGIN_API getClassInfoUnicode(int32 index,
                                         PClassInfoW* info) override {
    PClassInfo2 narrow;
    if (getClassInfo2(index, &narrow) != kResultOk) return kInvalidArgument;
    info->fromAscii(narrow);
    return kResultOk;
  }
  tresult PLUGIN_API setHostContext(FUnknown*) override { return kResultOk; }

  tresult PLUGIN_API createInstance(FIDString cid, FIDString iid,
                                    void** out) override {
    const FUID id = FUID::fromTUID(cid);
    FUnknown* made = nullptr;
    if (id == kUnitId) made = (new Processor())->unknownCast();
    if (id == kControlId) made = (new Controller())->unknownCast();
    if (id == kMonoId) made = (new Mono())->unknownCast();
    if (made == nullptr) return kNoInterface;
    const tresult result = made->queryInterface(iid, out);
    made->release();
    return result;
  }
};

std::string ownPath() {
  static const char kHere = 0;
  HMODULE own = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     reinterpret_cast<const wchar_t*>(&kHere), &own);
  char path[1024];
  return {path, GetModuleFileNameA(own, path, sizeof(path))};
}

}  // namespace

extern "C" __declspec(dllexport) IPluginFactory* PLUGIN_API
GetPluginFactory() {
  // Once it fails: a test puts the file there that says so.
  if (std::remove((ownPath() + ".fail").c_str()) == 0) return nullptr;
  static Factory factory;
  return &factory;
}
