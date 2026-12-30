// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A loaded VST3 plugin: everything about it but its render call, which is the
// core's (aud_host_vst3_unit.hpp). It runs in this process, so nothing guards
// the app against one that crashes. Every call into it comes from the thread
// of the plugins, and neither the caller nor the audio waits for that.

#ifndef AUD_HOST_VST3_PLUGIN_HPP
#define AUD_HOST_VST3_PLUGIN_HPP

#include <atomic>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "aud_audio_host.h"
#include "aud_host_catalog_win.hpp"
#include "aud_host_core.hpp"
#include "aud_host_vst3_params.hpp"
#include "aud_host_vst3_state.hpp"
#include "aud_host_vst3_window.hpp"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"

namespace aud_host {

// How long a plugin may take for a request, and for one that may load much: a
// state it is given, or its surface. Counted from the request on, so one that
// waits behind another is answered as well. Replaced by tests.
extern std::atomic<int64_t> answerNs;
extern std::atomic<int64_t> longAnswerNs;

// An answer to a request.
struct Answer {
  int32_t code = AUD_HOST_OK;
  std::shared_ptr<const std::string> data;
  std::string message;
  void moveTo(AudHostBytes* out) const;
};

// A parameter that the app may see.
struct Vst3Param {
  ParamID id = 0;
  std::string name;
  std::string unit;
  int32 stepCount = 0;
};

class Vst3Plugin : public std::enable_shared_from_this<Vst3Plugin> {
 public:
  Vst3Plugin(std::string id, std::optional<std::string> state,
             AudHostListener listener, void* user);

  void load();
  void close();

  uint64_t number() const { return core_->number(); }
  uint64_t lateBlocks() const { return core_->lateBlocks(); }
  int32_t status();
  Answer error();
  int32_t latency();
  bool hasSurface();
  Answer lastState();

  void save(int64_t token);
  void restore(int64_t token, std::string state);
  void params(int64_t token, int32_t first, int32_t count);
  void setParam(int64_t token, const std::string& id, double position);
  void showSurface(int64_t token, std::optional<std::string> title);
  void closeSurface(int64_t token);
  Answer takeAnswer(int64_t token);
  Answer takeChanges();

  // What the plugin tells its host. [any thread]
  void edited(ParamID id, double value);
  void stateChanged();
  void restart(int32 flags);

  // Looks after the plugin, several times per second; one that sits in a call
  // does not hold this up. [thread of the watch]
  void tick();

 private:
  // The objects of a plugin. [ui]
  struct Parts {
    Steinberg::IPtr<Steinberg::Vst::IComponent> component;
    Steinberg::IPtr<Steinberg::Vst::IAudioProcessor> processor;
    Steinberg::IPtr<Steinberg::Vst::IEditController> controller;
    Steinberg::IPtr<Steinberg::Vst::IConnectionPoint> componentPoint;
    Steinberg::IPtr<Steinberg::Vst::IConnectionPoint> controllerPoint;
    bool oneObject = false;
  };

  // Loading [ui]
  void open(const Installed& where);
  bool create(Steinberg::IPluginFactory* factory, std::string* error);
  bool createController(Steinberg::IPluginFactory* factory);
  void connect();
  void shareState();
  void end();
  // Runs when the plugin is there and when the graph names a format; the
  // second of them prepares it.
  void configure();
  void prepare(double rate, uint32_t frames);
  void arrange();
  std::vector<int32> channelsOf(Steinberg::Vst::BusDirection direction);
  bool setUp(double rate, uint32_t frames);
  bool activate(bool on);
  void play(std::vector<int32> outputs, double rate, uint32_t frames);
  // Takes the plugin from the thread of the core; false when it does not let
  // go of it.
  bool letGo();

  // The state [ui]
  bool setState(const Vst3State& state);
  int32_t keepState();
  void keepSoon();
  void settle();

  // The parameters [ui]
  void readList();
  void readMap();
  const Vst3Param* paramOf(const std::string& id) const;
  std::string describe(const Vst3Param& param);
  void compareValues();
  void takeNews();
  void changed(ParamID id);
  void tellChanges(const std::set<ParamID>& changes);
  void newList();
  void restarted();

  // The surface [ui]
  void show(int64_t token, const std::string& title);
  void hide();

  // Posts a task for this plugin, which is dropped once the plugin has ended;
  // `outside`: see UiThread::postOutside().
  void post(bool outside, std::function<void(Vst3Plugin&)> work);
  void failed(Failure failure);
  void give(int32_t status, int32_t code, const std::string& message);
  void tell(int32_t event, int64_t value);
  // Notes a request, which gets an answer after `limitNs` at the latest; false
  // when the plugin cannot take one, which is the answer then.
  bool request(int64_t token, int64_t limitNs);
  // Runs a request on the thread of the plugins, unless it was given up while
  // it waited there.
  void run(int64_t token, bool outside, std::function<void(Vst3Plugin&)> work);
  bool waits(int64_t token);
  void giveUp(int64_t now);
  void answer(int64_t token, Answer answer);

  const std::shared_ptr<Core> core_;
  const std::string id_;
  const std::shared_ptr<EditBox> edits_ = std::make_shared<EditBox>();
  const std::shared_ptr<EditRing> news_ = std::make_shared<EditRing>();

  // [ui]
  Parts parts_;
  bool ended_ = false;
  std::optional<std::string> initialState_;
  std::string name_;
  std::vector<Vst3Param> list_;
  std::unordered_map<ParamID, double> values_;  // what the app was told
  std::future<void> released_;  // while the core has the unit
  double rate_ = 0;
  uint32_t frames_ = 0;
  std::unique_ptr<Vst3Window> window_;

  std::atomic<bool> configuring_{false};
  std::atomic<Failure> failure_{Failure::none};  // for the next tick

  std::mutex mutex_;
  int32_t status_ = AUD_HOST_STATUS_LOADING;
  Answer error_;
  int32_t latency_ = 0;
  bool hasSurface_ = false;
  std::shared_ptr<const std::string> lastState_;
  int64_t keepAt_ = 0;  // when to read the state again; 0: no need
  int64_t keptAt_ = 0;
  int64_t keepTook_ = 0;
  std::map<int64_t, int64_t> open_;  // the requests, and when they are over
  int formats_ = 0;                  // rates the plugin has not yet taken
  int64_t formatBy_ = 0;             // when it has to have
  // Whether these wait on the thread of the plugins: once is enough.
  bool keeping_ = false;
  bool telling_ = false;
  bool taking_ = false;
  int32 restart_ = 0;  // the flags that wait there
  std::unordered_map<int64_t, Answer> answers_;
  bool stateMoved_ = false;
  std::set<ParamID> changes_;             // since the last tick
  std::map<ParamID, std::string> changed_;  // described, for Dart

  // Held while the listener runs, so that close() waits for it.
  std::recursive_mutex listenerMutex_;
  AudHostListener listener_;
  void* const user_;
};

}  // namespace aud_host

#endif  // AUD_HOST_VST3_PLUGIN_HPP
