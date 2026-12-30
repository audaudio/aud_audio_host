// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_vst3_plugin.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "aud_host_ui_thread.hpp"
#include "aud_host_vst3_context.hpp"
#include "aud_host_vst3_unit.hpp"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace aud_host {

std::atomic<int64_t> answerNs{8'000'000'000};
std::atomic<int64_t> longAnswerNs{30'000'000'000};

namespace {

// How often a plugin is looked after.
constexpr auto kTick = std::chrono::milliseconds(50);
// How long a state may change on before it is read, the least time between two
// reads, and how much longer than one read that time is at least.
constexpr int64_t kSettleNs = 200'000'000;
constexpr int64_t kKeepNs = 1'000'000'000;
constexpr int64_t kKeepRest = 20;
// How long the processor has to hear of the last edits before its state is
// read, and how long the core has to let go of it.
constexpr int64_t kEditsNs = 1'000'000'000;
constexpr auto kLetGo = std::chrono::seconds(1);

// Looks after all plugins on a thread that no plugin ever holds up.
class Watch {
 public:
  static Watch& get() {
    static auto* watch = new Watch();
    return *watch;
  }

  void add(std::weak_ptr<Vst3Plugin> plugin) {
    std::lock_guard<std::mutex> lock(mutex_);
    plugins_.push_back(std::move(plugin));
    added_.notify_all();
  }

 private:
  Watch() {
    std::thread([this] { run(); }).detach();
  }

  void run() {
    while (true) {
      std::vector<std::weak_ptr<Vst3Plugin>> plugins;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        std::erase_if(plugins_, [](const auto& it) { return it.expired(); });
        added_.wait(lock, [this] { return !plugins_.empty(); });
        plugins = plugins_;
      }
      for (const auto& weak : plugins) {
        if (auto plugin = weak.lock()) plugin->tick();
      }
      std::this_thread::sleep_for(kTick);
    }
  }

  std::mutex mutex_;
  std::condition_variable added_;
  std::vector<std::weak_ptr<Vst3Plugin>> plugins_;
};

}  // namespace

void Answer::moveTo(AudHostBytes* out) const {
  *out = AudHostBytes{};
  out->code = code;
  if (data != nullptr) {
    out->size = data->size();
    out->data = static_cast<uint8_t*>(malloc(std::max<size_t>(1, out->size)));
    std::memcpy(out->data, data->data(), out->size);
  }
  if (!message.empty()) out->message = _strdup(message.c_str());
}

// ############################################################################
// The host as the plugin sees it

HostContext& HostContext::get() {
  static auto* context = new HostContext();
  return *context;
}

tresult HostContext::getName(String128 name) {
  constexpr char16_t kName[] = u"aud_audio_host";
  std::copy_n(kName, std::size(kName), name);
  return kResultOk;
}

// ############################################################################

Vst3Plugin::Vst3Plugin(std::string id, std::optional<std::string> state,
                       AudHostListener listener, void* user)
    : core_(Core::create()),
      id_(std::move(id)),
      initialState_(std::move(state)),
      listener_(listener),
      user_(user) {
  if (initialState_) {
    lastState_ = std::make_shared<std::string>(*initialState_);
  }
}

void Vst3Plugin::load() {
  std::weak_ptr<Vst3Plugin> weak = weak_from_this();
  core_->listen(
      [weak](Failure failure) {
        if (auto self = weak.lock()) self->failure_ = failure;
      },
      [weak](double rate, uint32_t frames) {
        auto self = weak.lock();
        if (self == nullptr) return;
        {
          std::lock_guard<std::mutex> lock(self->mutex_);
          self->formats_ += 1;
          self->formatBy_ = nowNs() + longAnswerNs;
        }
        self->post(false, [rate, frames](Vst3Plugin& plugin) {
          plugin.rate_ = rate;
          plugin.frames_ = frames;
          plugin.configure();
          std::lock_guard<std::mutex> lock(plugin.mutex_);
          plugin.formats_ -= 1;
        });
      });
  Watch::get().add(weak);

  const auto found = [weak](std::optional<Installed> where) {
    auto self = weak.lock();
    if (self == nullptr) return;
    if (!where) {
      return self->give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_MISSING,
                        "The plugin is not installed.");
    }
    self->post(false, [where](Vst3Plugin& plugin) { plugin.open(*where); });
  };
  // The id of an audio unit in a document from a Mac needs no look into the
  // folders.
  TUID id;
  classIdOf(id_, id) ? Catalog::get().find(id_, found) : found(std::nullopt);
}

void Vst3Plugin::post(bool outside, std::function<void(Vst3Plugin&)> work) {
  auto task = [self = shared_from_this(), work = std::move(work)] {
    if (!self->ended_) work(*self);
  };
  outside ? UiThread::get().postOutside(std::move(task))
          : UiThread::get().post(std::move(task));
}

void Vst3Plugin::close() {
  {
    std::lock_guard<std::recursive_mutex> lock(listenerMutex_);
    listener_ = nullptr;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = AUD_HOST_STATUS_CLOSED;
    open_.clear();
    answers_.clear();
  }
  core_->close();
  post(true, [](Vst3Plugin& self) {
    self.window_ = nullptr;
    self.end();
    self.ended_ = true;
  });
}

// ............................................................................
// Loading [ui]

void Vst3Plugin::open(const Installed& where) {
  if (status() != AUD_HOST_STATUS_LOADING) return;
  name_ = where.plugin.name;
  std::string error;
  IPluginFactory* factory = loadModule(where.library, &error);
  if (factory == nullptr || !create(factory, &error)) {
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_LOAD, error);
  }
  shareState();
  readList();
  readMap();
  configure();
}

bool Vst3Plugin::create(IPluginFactory* factory, std::string* error) {
  HostContext& host = HostContext::get();
  if (auto more = U::cast<IPluginFactory3>(factory)) {
    more->setHostContext(&host);
  }
  TUID id;
  classIdOf(id_, id);
  IComponent* component = nullptr;
  if (factory->createInstance(id, IComponent::iid,
                              reinterpret_cast<void**>(&component)) !=
          kResultOk ||
      component == nullptr) {
    *error = "The plugin cannot be created.";
    return false;
  }
  auto made = owned(component);
  if (made->initialize(&host) != kResultOk) {
    *error = "The plugin does not start.";
    return false;
  }
  parts_.component = made;
  parts_.processor = U::cast<IAudioProcessor>(made);
  if (parts_.processor == nullptr ||
      parts_.processor->canProcessSampleSize(kSample32) != kResultTrue) {
    *error = "The plugin renders no sound.";
    return false;
  }
  if (!createController(factory)) {
    *error = "The plugin has no parameters.";
    return false;
  }
  connect();
  return true;
}

// The controller is the same object as the component, or one of a class that
// the component names.
bool Vst3Plugin::createController(IPluginFactory* factory) {
  parts_.controller = U::cast<IEditController>(parts_.component);
  parts_.oneObject = parts_.controller != nullptr;
  TUID id;
  if (!parts_.oneObject &&
      parts_.component->getControllerClassId(id) == kResultOk) {
    IEditController* controller = nullptr;
    factory->createInstance(id, IEditController::iid,
                            reinterpret_cast<void**>(&controller));
    auto made = owned(controller);
    if (made == nullptr || made->initialize(&HostContext::get()) != kResultOk) {
      return false;
    }
    parts_.controller = made;
  }
  if (parts_.controller == nullptr) return false;
  auto handler = owned(new ComponentHandler(weak_from_this()));
  parts_.controller->setComponentHandler(handler);
  return true;
}

// Lets the two halves talk to each other.
void Vst3Plugin::connect() {
  if (parts_.oneObject) return;
  parts_.componentPoint = U::cast<IConnectionPoint>(parts_.component);
  parts_.controllerPoint = U::cast<IConnectionPoint>(parts_.controller);
  if (parts_.componentPoint == nullptr || parts_.controllerPoint == nullptr) {
    return;
  }
  parts_.componentPoint->connect(parts_.controllerPoint);
  parts_.controllerPoint->connect(parts_.componentPoint);
}

// The controller starts with the values of the processor.
void Vst3Plugin::shareState() {
  if (parts_.oneObject) return;
  auto stream = owned(new StateStream());
  if (parts_.component->getState(stream) != kResultOk) return;
  stream->seek(0, IBStream::kIBSeekSet, nullptr);
  parts_.controller->setComponentState(stream);
}

// Ends the plugin. One that the core does not let go of stays as it is, or its
// code would run on what is gone.
void Vst3Plugin::end() {
  if (parts_.controller != nullptr) {
    parts_.controller->setComponentHandler(nullptr);
  }
  if (!letGo()) {
    new Parts(std::move(parts_));
    parts_ = Parts();
    return;
  }
  if (parts_.processor != nullptr && rate_ > 0) activate(false);
  if (parts_.componentPoint != nullptr && parts_.controllerPoint != nullptr) {
    parts_.componentPoint->disconnect(parts_.controllerPoint);
    parts_.controllerPoint->disconnect(parts_.componentPoint);
  }
  if (parts_.controller != nullptr && !parts_.oneObject) {
    parts_.controller->terminate();
  }
  if (parts_.component != nullptr) parts_.component->terminate();
  parts_ = Parts();
}

// ............................................................................
// The format [ui]

void Vst3Plugin::configure() {
  if (parts_.controller == nullptr || rate_ <= 0) return;
  const int32_t now = status();
  if (now != AUD_HOST_STATUS_LOADING && now != AUD_HOST_STATUS_READY) return;
  // While the format changes, nobody asks the plugin for a block, so check()
  // does not notice that it hangs.
  if (!letGo()) return core_->fail(Failure::hangs);
  // What it announces of itself meanwhile is what it is about to be asked.
  configuring_ = true;
  prepare(rate_, frames_);
  configuring_ = false;
}

void Vst3Plugin::prepare(double rate, uint32_t frames) {
  const bool first = status() == AUD_HOST_STATUS_LOADING;
  if (!first) activate(false);
  if (first && initialState_) {
    const auto state = unpackState(id_, *initialState_);
    if (!state || !setState(*state)) {
      return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_STATE,
                  "The state cannot be read.");
    }
  }
  arrange();
  std::vector<int32> outputs = channelsOf(kOutput);
  if (outputs.empty() || outputs[0] == 0) {
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_FORMAT,
                "The plugin has no output.");
  }
  if (!setUp(rate, frames)) {
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_FORMAT,
                "The plugin does not take the rate of the graph.");
  }
  if (!activate(true)) {
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_LOAD,
                "The plugin does not start.");
  }
  play(std::move(outputs), rate, frames);
  if (!core_->waitUntilTaken(Core::kOfflineHangNs)) {
    return core_->fail(Failure::hangs);
  }
  {
    const bool shows =
        first && Vst3Window::viewOf(parts_.controller) != nullptr;
    const auto latency =
        static_cast<int32_t>(parts_.processor->getLatencySamples());
    std::lock_guard<std::mutex> lock(mutex_);
    latency_ = latency;
    hasSurface_ = hasSurface_ || shows;
  }
  if (!first) return;
  initialState_ = std::nullopt;
  // The first state is there before anybody can ask for it.
  keepState();
  give(AUD_HOST_STATUS_READY, AUD_HOST_OK, {});
}

// Asks for two channels at the first output and leaves the rest as it is. The
// plugin may refuse; what it has then counts.
void Vst3Plugin::arrange() {
  const auto arrangements = [this](BusDirection direction) {
    std::vector<SpeakerArrangement> all;
    const int32 count = parts_.component->getBusCount(kAudio, direction);
    for (int32 i = 0; i < count; ++i) {
      SpeakerArrangement one = SpeakerArr::kEmpty;
      parts_.processor->getBusArrangement(direction, i, one);
      all.push_back(one);
    }
    return all;
  };
  std::vector<SpeakerArrangement> ins = arrangements(kInput);
  std::vector<SpeakerArrangement> outs = arrangements(kOutput);
  if (outs.empty() || outs[0] == SpeakerArr::kStereo) return;
  outs[0] = SpeakerArr::kStereo;
  parts_.processor->setBusArrangements(ins.data(), int32(ins.size()),
                                       outs.data(), int32(outs.size()));
}

std::vector<int32> Vst3Plugin::channelsOf(BusDirection direction) {
  std::vector<int32> all;
  const int32 count = parts_.component->getBusCount(kAudio, direction);
  for (int32 i = 0; i < count; ++i) {
    BusInfo bus{};
    const bool known = parts_.component->getBusInfo(kAudio, direction, i,
                                                    bus) == kResultOk;
    all.push_back(known ? std::max<int32>(0, bus.channelCount) : 0);
  }
  return all;
}

bool Vst3Plugin::setUp(double rate, uint32_t frames) {
  ProcessSetup setup{kRealtime, kSample32, int32(frames), rate};
  const tresult result = parts_.processor->setupProcessing(setup);
  return result == kResultOk || result == kNotImplemented;
}

// Only the first output is heard, and nothing goes in but notes.
bool Vst3Plugin::activate(bool on) {
  if (!on) {
    parts_.processor->setProcessing(false);
    return parts_.component->setActive(false) == kResultOk;
  }
  for (const BusDirection direction : {kInput, kOutput}) {
    for (const MediaType type : {kAudio, kEvent}) {
      const int32 count = parts_.component->getBusCount(type, direction);
      const bool wanted = (type == kAudio) == (direction == kOutput);
      for (int32 i = 0; i < count; ++i) {
        parts_.component->activateBus(type, direction, i, wanted && i == 0);
      }
    }
  }
  const tresult result = parts_.component->setActive(true);
  parts_.processor->setProcessing(true);
  return result == kResultOk || result == kNotImplemented;
}

void Vst3Plugin::play(std::vector<int32> outputs, double rate,
                      uint32_t frames) {
  static_assert(kInfiniteTail == AUD_TAIL_INFINITE);
  core_->tailFrames.store(parts_.processor->getTailSamples());
  Vst3Unit::Setup setup{parts_.processor, edits_, news_,  channelsOf(kInput),
                        std::move(outputs), rate, frames, {}};
  released_ = setup.released.get_future();
  core_->setUnit(std::make_shared<Vst3Unit>(std::move(setup)), rate, frames);
}

bool Vst3Plugin::letGo() {
  if (!released_.valid()) return true;
  core_->setUnit(nullptr, rate_, frames_);
  if (released_.wait_for(kLetGo) != std::future_status::ready) return false;
  released_ = {};
  return true;
}

// ............................................................................
// What the plugin announces

// Some plugins call it from any thread and many times in a row, so it only
// notes what is asked for.
void Vst3Plugin::restart(int32 flags) {
  if (configuring_) flags &= ~(kReloadComponent | kIoChanged | kLatencyChanged);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool waits = restart_ != 0;
    restart_ |= flags;
    if (waits || restart_ == 0) return;
  }
  post(false, [](Vst3Plugin& self) { self.restarted(); });
}

void Vst3Plugin::restarted() {
  int32 flags = 0;
  int32 latency = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    std::swap(flags, restart_);
    latency = latency_;
  }
  if (parts_.controller == nullptr) return;
  const bool otherLatency =
      (flags & kLatencyChanged) != 0 &&
      int32(parts_.processor->getLatencySamples()) != latency;
  if ((flags & (kReloadComponent | kIoChanged)) != 0 || otherLatency) {
    configure();
  }
  if ((flags & (kReloadComponent | kParamTitlesChanged)) != 0) {
    newList();
    readMap();
  } else {
    if ((flags & kParamValuesChanged) != 0) compareValues();
    if ((flags & kMidiCCAssignmentChanged) != 0) readMap();
  }
  std::lock_guard<std::mutex> lock(mutex_);
  keepSoon();
}

// ............................................................................
// Failure

void Vst3Plugin::tick() {
  const int64_t now = nowNs();
  core_->check(now);
  const Failure failure = failure_.exchange(Failure::none);
  if (failure != Failure::none) failed(failure);
  giveUp(now);
  bool keep = false;
  bool tellState = false;
  bool take = false;
  std::set<ParamID> changes;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ != AUD_HOST_STATUS_READY) return;
    // Nothing piles up behind a plugin that does not come back from a call.
    if (keepAt_ != 0 && now >= keepAt_ && !keeping_) {
      keepAt_ = 0;
      keep = keeping_ = true;
    }
    if (!taking_ && !news_->empty()) take = taking_ = true;
    std::swap(tellState, stateMoved_);
    if (!telling_) {
      changes.swap(changes_);
      telling_ = !changes.empty();
    }
  }
  if (tellState) tell(AUD_HOST_EVENT_STATE, 0);
  if (take) {
    post(false, [](Vst3Plugin& self) {
      self.takeNews();
      std::lock_guard<std::mutex> lock(self.mutex_);
      self.taking_ = false;
    });
  }
  if (!changes.empty()) {
    post(false, [changes = std::move(changes)](Vst3Plugin& self) {
      self.tellChanges(changes);
      std::lock_guard<std::mutex> lock(self.mutex_);
      self.telling_ = false;
    });
  }
  if (keep) {
    post(false, [](Vst3Plugin& self) {
      self.keepState();
      std::lock_guard<std::mutex> lock(self.mutex_);
      self.keeping_ = false;
    });
  }
}

// Answers the requests that waited too long. The plugin stays ready: it may
// still play, and it may come back, e.g. after it loaded something large. Only
// one that never took the rate of the graph has failed, for it is silent.
void Vst3Plugin::giveUp(int64_t now) {
  std::vector<int64_t> over;
  bool stuck = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [token, by] : open_) {
      if (now >= by) over.push_back(token);
    }
    for (int64_t token : over) {
      open_.erase(token);
      answers_[token] = {AUD_HOST_ERROR_HANGS, nullptr,
                         "The plugin does not answer."};
    }
    stuck = status_ == AUD_HOST_STATUS_READY && formats_ > 0 &&
            now >= formatBy_;
  }
  if (stuck) core_->fail(Failure::hangs);
  for (int64_t token : over) tell(AUD_HOST_EVENT_ANSWER, token);
}

void Vst3Plugin::failed(Failure failure) {
  const bool hangs = failure == Failure::hangs;
  give(AUD_HOST_STATUS_FAILED,
       hangs ? AUD_HOST_ERROR_HANGS : AUD_HOST_ERROR_ENDED,
       hangs ? "The plugin does not answer." : "The plugin ended.");
  post(true, [](Vst3Plugin& self) { self.hide(); });
}

void Vst3Plugin::give(int32_t status, int32_t code,
                      const std::string& message) {
  std::map<int64_t, int64_t> open;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // Failed and closed are final.
    if (status_ != AUD_HOST_STATUS_LOADING &&
        status_ != AUD_HOST_STATUS_READY) {
      return;
    }
    status_ = status;
    error_ = {code, nullptr, message};
    if (status != AUD_HOST_STATUS_READY) open.swap(open_);
    for (const auto& request : open) {
      answers_[request.first] = {code, nullptr, message};
    }
  }
  tell(AUD_HOST_EVENT_STATUS, status);
  for (const auto& request : open) tell(AUD_HOST_EVENT_ANSWER, request.first);
}

void Vst3Plugin::tell(int32_t event, int64_t value) {
  std::lock_guard<std::recursive_mutex> lock(listenerMutex_);
  if (listener_ != nullptr) listener_(user_, event, value);
}

// ............................................................................
// What Dart reads

int32_t Vst3Plugin::status() {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

Answer Vst3Plugin::error() {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

int32_t Vst3Plugin::latency() {
  std::lock_guard<std::mutex> lock(mutex_);
  return latency_;
}

bool Vst3Plugin::hasSurface() {
  std::lock_guard<std::mutex> lock(mutex_);
  return hasSurface_;
}

Answer Vst3Plugin::lastState() {
  std::lock_guard<std::mutex> lock(mutex_);
  return {AUD_HOST_OK, lastState_, {}};
}

// ............................................................................
// Requests

bool Vst3Plugin::request(int64_t token, int64_t limitNs) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ == AUD_HOST_STATUS_READY) {
      open_[token] = nowNs() + limitNs;
      return true;
    }
    answers_[token] = {
        error_.code == AUD_HOST_OK ? AUD_HOST_ERROR_CLOSED : error_.code,
        nullptr,
        error_.message.empty() ? "The plugin is not ready." : error_.message};
  }
  tell(AUD_HOST_EVENT_ANSWER, token);
  return false;
}

void Vst3Plugin::answer(int64_t token, Answer answer) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // The plugin failed or closed meanwhile, or took too long, which was the
    // answer.
    if (open_.erase(token) == 0) return;
    answers_[token] = std::move(answer);
  }
  tell(AUD_HOST_EVENT_ANSWER, token);
}

bool Vst3Plugin::waits(int64_t token) {
  std::lock_guard<std::mutex> lock(mutex_);
  return open_.contains(token);
}

void Vst3Plugin::run(int64_t token, bool outside,
                     std::function<void(Vst3Plugin&)> work) {
  post(outside, [token, work = std::move(work)](Vst3Plugin& self) {
    if (self.waits(token)) work(self);
  });
}

Answer Vst3Plugin::takeAnswer(int64_t token) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = answers_.find(token);
  if (it == answers_.end()) return {AUD_HOST_ERROR_CLOSED, nullptr, {}};
  Answer answer = std::move(it->second);
  answers_.erase(it);
  return answer;
}

// ............................................................................
// State

// Gives both halves their part. [ui]
bool Vst3Plugin::setState(const Vst3State& state) {
  auto component = owned(new StateStream(state.component));
  if (parts_.component->setState(component) != kResultOk) return false;
  if (parts_.oneObject) return true;
  component->seek(0, IBStream::kIBSeekSet, nullptr);
  parts_.controller->setComponentState(component);
  if (!state.controller.empty()) {
    auto controller = owned(new StateStream(state.controller));
    parts_.controller->setState(controller);
  }
  return true;
}

// Reads the state and keeps it; why there is none if so. [ui]
int32_t Vst3Plugin::keepState() {
  const int64_t start = nowNs();
  settle();
  auto component = owned(new StateStream());
  auto controller = owned(new StateStream());
  const bool known = parts_.component->getState(component) == kResultOk;
  if (known && !parts_.oneObject) parts_.controller->getState(controller);
  std::shared_ptr<const std::string> bytes;
  if (known) {
    bytes = std::make_shared<std::string>(
        packState(id_, {component->bytes(), controller->bytes()}));
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (known) lastState_ = bytes;
  keptAt_ = nowNs();
  keepTook_ = keptAt_ - start;
  return known ? AUD_HOST_OK : AUD_HOST_ERROR_STATE;
}

// Waits until both halves have the same values. A processor that hangs in a
// render does not hold this up for long. [ui]
void Vst3Plugin::settle() {
  const int64_t end = nowNs() + kEditsNs;
  while (!edits_->settled() && core_->failure() == Failure::none &&
         nowNs() < end) {
    core_->ping();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  takeNews();
}

// Notes the change; tick() tells of it. [any thread]
void Vst3Plugin::stateChanged() {
  std::lock_guard<std::mutex> lock(mutex_);
  stateMoved_ = true;
  keepSoon();
}

// The state has to be read again, but not all the time: a parameter may move
// for hours, and the state of some plugins takes long. Under mutex_.
void Vst3Plugin::keepSoon() {
  if (keepAt_ != 0) return;
  keepAt_ = std::max(nowNs() + kSettleNs,
                     keptAt_ + std::max(kKeepNs, keepTook_ * kKeepRest));
}

void Vst3Plugin::save(int64_t token) {
  if (!request(token, answerNs)) return;
  run(token, false, [token](Vst3Plugin& self) {
    const int32_t code = self.keepState();
    if (code == AUD_HOST_OK) return self.answer(token, self.lastState());
    self.answer(token, {code, nullptr,
                        "The plugin gives no state that can be kept."});
  });
}

void Vst3Plugin::restore(int64_t token, std::string bytes) {
  if (!request(token, longAnswerNs)) return;
  run(token, false, [token, bytes = std::move(bytes)](Vst3Plugin& self) {
    const auto state = unpackState(self.id_, bytes);
    if (!state || !self.setState(*state)) {
      return self.answer(token, {AUD_HOST_ERROR_STATE, nullptr,
                                 "The state cannot be read."});
    }
    self.compareValues();
    self.keepState();
    self.answer(token, {});
  });
}

// ............................................................................
// Surface

void Vst3Plugin::showSurface(int64_t token, std::optional<std::string> title) {
  if (!request(token, longAnswerNs)) return;
  run(token, false, [token, title](Vst3Plugin& self) {
    self.show(token, title.value_or(self.name_));
  });
}

void Vst3Plugin::show(int64_t token, const std::string& title) {
  const bool fresh = window_ == nullptr;
  if (fresh) {
    std::weak_ptr<Vst3Plugin> weak = weak_from_this();
    auto view = Vst3Window::viewOf(parts_.controller);
    if (view != nullptr) {
      // The person closes the window while it handles a message.
      window_ = Vst3Window::create(view, [weak] {
        auto self = weak.lock();
        if (self == nullptr) return;
        self->post(true, [](Vst3Plugin& plugin) { plugin.hide(); });
      });
    }
    if (window_ == nullptr) {
      return answer(token, {AUD_HOST_ERROR_SURFACE, nullptr,
                            "The plugin has no surface."});
    }
    // A surface nobody waits for any more must not pop up.
    if (!waits(token)) {
      window_ = nullptr;
      return;
    }
  }
  window_->show(title);
  answer(token, {});
  if (fresh) tell(AUD_HOST_EVENT_SURFACE, 1);
}

void Vst3Plugin::hide() {
  if (window_ == nullptr) return;
  window_ = nullptr;
  tell(AUD_HOST_EVENT_SURFACE, 0);
}

void Vst3Plugin::closeSurface(int64_t token) {
  if (!request(token, answerNs)) return;
  run(token, true, [token](Vst3Plugin& self) {
    self.hide();
    self.answer(token, {});
  });
}

}  // namespace aud_host
