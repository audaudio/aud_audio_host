// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_plugin.hpp"

#import <AVFoundation/AVFoundation.h>

#include <mach/mach_time.h>

#include <algorithm>
#include <cmath>

// Hears what a unit announces through key-value observing.
@interface AudHostObserver : NSObject
- (instancetype)initWithUnit:(AUAudioUnit*)unit
                      plugin:(std::weak_ptr<aud_host::Plugin>)plugin;
- (void)stop;
@end

@implementation AudHostObserver {
  AUAudioUnit* _unit;
  std::weak_ptr<aud_host::Plugin> _plugin;
  id _invalidation;
}

static NSArray<NSString*>* const kStateKeys =
    @[ @"fullState", @"fullStateForDocument" ];

- (instancetype)initWithUnit:(AUAudioUnit*)unit
                      plugin:(std::weak_ptr<aud_host::Plugin>)plugin {
  self = [super init];
  _unit = unit;
  _plugin = plugin;
  for (NSString* key in kStateKeys) {
    [unit addObserver:self forKeyPath:key options:0 context:nullptr];
  }
  for (NSString* key in @[ @"latency", @"parameterTree" ]) {
    [unit addObserver:self forKeyPath:key options:0 context:nullptr];
  }
  // Comes on iOS, was never seen on a Mac.
  _invalidation = [NSNotificationCenter.defaultCenter
      addObserverForName:(__bridge NSString*)
                             kAudioComponentInstanceInvalidationNotification
                  object:unit
                   queue:nil
              usingBlock:^(NSNotification*) {
                if (auto strong = plugin.lock()) strong->invalidated();
              }];
  return self;
}

- (void)stop {
  for (NSString* key in kStateKeys) {
    [_unit removeObserver:self forKeyPath:key];
  }
  for (NSString* key in @[ @"latency", @"parameterTree" ]) {
    [_unit removeObserver:self forKeyPath:key];
  }
  [NSNotificationCenter.defaultCenter removeObserver:_invalidation];
}

- (void)observeValueForKeyPath:(NSString*)key
                      ofObject:(id)object
                        change:(NSDictionary*)change
                       context:(void*)context {
  auto plugin = _plugin.lock();
  if (plugin == nullptr) return;
  if ([key isEqualToString:@"latency"]) {
    plugin->latencyChanged();
  } else if ([key isEqualToString:@"parameterTree"]) {
    plugin->listChanged();
  } else {
    plugin->stateChanged();
  }
}
@end

namespace aud_host {

Loader loader =
    ^(AudioComponentDescription d, void (^done)(AUAudioUnit*, NSError*)) {
      [AUAudioUnit
          instantiateWithComponentDescription:d
                                      options:
                                          kAudioComponentInstantiation_LoadOutOfProcess
                            completionHandler:done];
    };

std::atomic<int64_t> answerNs{8'000'000'000};
std::atomic<int64_t> longAnswerNs{30'000'000'000};

namespace {
// userCanceledErr, which only the headers of macOS name.
constexpr NSInteger kUserCanceled = -128;
}  // namespace

int32_t loadCode(NSError* error, bool hasUnit) {
  for (NSError* e = error; e != nil; e = e.userInfo[NSUnderlyingErrorKey]) {
    if (e.code == kUserCanceled) return AUD_HOST_ERROR_REFUSED;
  }
  return error != nil || !hasUnit ? AUD_HOST_ERROR_LOAD : AUD_HOST_OK;
}

bool lostHelper(NSError* error) {
  return [error.domain isEqualToString:NSCocoaErrorDomain] &&
         error.code >= NSXPCConnectionErrorMinimum &&
         error.code <= NSXPCConnectionErrorMaximum;
}

void Answer::moveTo(AudHostBytes* out) {
  *out = AudHostBytes{};
  out->code = code;
  if (data != nil) {
    out->size = data.length;
    out->data = static_cast<uint8_t*>(malloc(std::max<size_t>(1, out->size)));
    memcpy(out->data, data.bytes, out->size);
  }
  if (message != nil) out->message = strdup(message.UTF8String);
}

namespace {

NSData* json(id object) {
  return [NSJSONSerialization dataWithJSONObject:object options:0 error:nil];
}

// How often a load is tried whose helper process went away, and the pause in
// between.
constexpr int kAttempts = 10;
constexpr int64_t kRetryNs = 200'000'000;
// How often the plugin is looked after.
constexpr int64_t kTickNs = 100'000'000;
// How long a state may change on before it is read, the least time between two
// reads, and how much longer than one read that time is at least.
constexpr int64_t kSettleNs = 200'000'000;
constexpr int64_t kKeepNs = 1'000'000'000;
constexpr int64_t kKeepRest = 20;

// ############################################################################
// The render call of an audio unit. [thread of the core]
class AudioUnitSource : public Unit {
 public:
  AudioUnitSource(AUAudioUnit* unit, bool mono, dispatch_semaphore_t released)
      : unit_(unit),
        render_(unit.renderBlock),
        midi_(unit.scheduleMIDIEventBlock),
        released_(released),
        mono_(mono) {
    list_ = static_cast<AudioBufferList*>(
        calloc(1, sizeof(AudioBufferList) + sizeof(AudioBuffer)));
    list_->mNumberBuffers = mono ? 1 : 2;
  }

  // The last reference to a unit must not go on the real-time thread.
  ~AudioUnitSource() override {
    free(list_);
    AUAudioUnit* unit = unit_;
    dispatch_semaphore_t released = released_;
    render_ = nil;
    midi_ = nil;
    unit_ = nil;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
      (void)unit;
      dispatch_semaphore_signal(released);
    });
  }

  Rendered render(const Midi* midi, uint32_t count, uint32_t frames,
                  float* left, float* right) override {
    if (midi_ != nil) {
      for (uint32_t i = 0; i < count; ++i) {
        midi_(AUEventSampleTime(position_) + midi[i].offset, 0, midi[i].length,
              midi[i].bytes);
      }
    }
    float* channels[2] = {left, right};
    for (uint32_t c = 0; c < list_->mNumberBuffers; ++c) {
      list_->mBuffers[c] = {1, UInt32(frames * sizeof(float)), channels[c]};
    }
    const OSStatus status = pull(frames);
    position_ += frames;
    if (status != noErr) return alive() ? Rendered::failed : Rendered::gone;
    // A unit may answer with buffers of its own.
    for (uint32_t c = 0; c < list_->mNumberBuffers; ++c) {
      const void* data = list_->mBuffers[c].mData;
      if (data != channels[c] && data != nullptr) {
        memcpy(channels[c], data, frames * sizeof(float));
      }
    }
    if (mono_) memcpy(right, left, frames * sizeof(float));
    // One sample that is no number would silence every filter behind it.
    float check = 0;
    for (uint32_t i = 0; i < frames; ++i) check += (left[i] + right[i]) * 0;
    return check == 0 ? Rendered::ok : Rendered::failed;
  }

  // A unit whose process ended refuses even a render of no frames; a living
  // one does not notice it.
  bool alive() override {
    for (uint32_t c = 0; c < list_->mNumberBuffers; ++c) {
      list_->mBuffers[c] = {1, 0, &nothing_};
    }
    const OSStatus status = pull(0);
    return status != kAudioComponentErr_InstanceInvalidated;
  }

 private:
  OSStatus pull(uint32_t frames) {
    AudioTimeStamp time{};
    time.mSampleTime = position_;
    time.mHostTime = mach_absolute_time();
    time.mFlags = kAudioTimeStampSampleTimeValid | kAudioTimeStampHostTimeValid;
    AudioUnitRenderActionFlags flags = 0;
    return render_(&flags, &time, frames, 0, list_, nil);
  }

  AUAudioUnit* unit_;
  AURenderBlock render_;
  AUScheduleMIDIEventBlock midi_;
  dispatch_semaphore_t released_;
  const bool mono_;
  AudioBufferList* list_;
  double position_ = 0;
  float nothing_ = 0;
};

}  // namespace

// ############################################################################

Plugin::Plugin(NSString* id, NSData* state, AudHostListener listener,
               void* user)
    : core_(Core::create()),
      id_([id copy]),
      queue_(dispatch_queue_create("aud.host.plugin",
                                   dispatch_queue_attr_make_with_qos_class(
                                       DISPATCH_QUEUE_SERIAL,
                                       QOS_CLASS_USER_INITIATED, 0))),
      initialState_(state),
      lastState_(state),
      listener_(listener),
      user_(user) {}

void Plugin::load() {
  std::weak_ptr<Plugin> weak = weak_from_this();
  core_->listen(
      [weak](Failure failure) {
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
                       ^{
                         if (auto self = weak.lock()) self->failed(failure);
                       });
      },
      [weak](double rate, uint32_t frames) {
        auto self = weak.lock();
        if (self == nullptr) return;
        {
          std::lock_guard<std::mutex> lock(self->mutex_);
          self->formats_ += 1;
          self->formatBy_ = nowNs() + longAnswerNs;
        }
        dispatch_async(self->queue_, ^{
          self->rate_ = rate;
          self->frames_ = frames;
          self->configure();
          std::lock_guard<std::mutex> lock(self->mutex_);
          self->formats_ -= 1;
        });
      });
  timer_ = dispatch_source_create(
      DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
      dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0));
  dispatch_source_set_timer(timer_, dispatch_time(DISPATCH_TIME_NOW, kTickNs),
                            kTickNs, kTickNs / 10);
  dispatch_source_set_event_handler(timer_, ^{
    if (auto self = weak.lock()) self->tick();
  });
  dispatch_resume(timer_);

  AudioComponentDescription description;
  if (!descriptionOf(id_, &description) ||
      AudioComponentFindNext(nullptr, &description) == nullptr) {
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_MISSING,
                @"The plugin is not installed.");
  }
  attempt(description);
}

// Asks the system for the unit. No limit on the time: the person may be
// reading the warning of macOS.
void Plugin::attempt(const AudioComponentDescription& description) {
  std::weak_ptr<Plugin> weak = weak_from_this();
  loader(description, ^(AUAudioUnit* unit, NSError* error) {
    auto self = weak.lock();
    if (self == nullptr) return;
    dispatch_async(self->queue_, ^{
      if (!self->triesAgain(error)) self->loaded(unit, error);
    });
  });
}

// Loads the unit again after an error that another try gets around. A load
// may meet the process that is ending, and so may what comes after it.
// [queue_]
bool Plugin::triesAgain(NSError* error) {
  if (!lostHelper(error) || attempts_ >= kAttempts ||
      status() != AUD_HOST_STATUS_LOADING) {
    return false;
  }
  attempts_ += 1;
  unit_ = nil;
  auto self = shared_from_this();
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, kRetryNs), queue_, ^{
    AudioComponentDescription description;
    descriptionOf(self->id_, &description);
    self->attempt(description);
  });
  return true;
}

void Plugin::close() {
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
  dispatch_source_cancel(timer_);
  auto self = shared_from_this();
  dispatch_async(dispatch_get_main_queue(), ^{
    [self->surface_ close];
    self->surface_ = nil;
  });
  dispatch_async(queue_, ^{
    self->unobserve();
    if (self->letGo()) [self->unit_ deallocateRenderResources];
    self->unit_ = nil;
  });
}

// ............................................................................
// Loading [queue_]

void Plugin::loaded(AUAudioUnit* unit, NSError* error) {
  if (status() != AUD_HOST_STATUS_LOADING) return;
  const int32_t code = loadCode(error, unit != nil);
  if (code != AUD_HOST_OK) {
    return give(code == AUD_HOST_ERROR_REFUSED ? AUD_HOST_STATUS_REFUSED
                                               : AUD_HOST_STATUS_FAILED,
                code, error.localizedDescription);
  }
  unit_ = unit;
  configure();
}

// Runs when the unit is there and when the graph names a format; the second
// of them prepares the unit.
void Plugin::configure() {
  if (unit_ == nil || rate_ <= 0) return;
  const int32_t now = status();
  if (now != AUD_HOST_STATUS_LOADING && now != AUD_HOST_STATUS_READY) return;
  // While the format changes, nobody asks the unit for a block, so check() does
  // not notice that it hangs.
  if (!letGo()) return core_->fail(Failure::hangs);
  [unit_ deallocateRenderResources];
  prepare(rate_, frames_);
}

void Plugin::prepare(double rate, uint32_t frames) {
  NSError* error = nil;
  if (unit_.outputBusses.count == 0) {
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_FORMAT,
                @"The plugin has no output.");
  }
  bool ok = false;
  bool mono = false;
  for (AVAudioChannelCount channels : {2u, 1u}) {
    AVAudioFormat* format =
        [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate
                                                       channels:channels];
    ok = [unit_.outputBusses[0] setFormat:format error:&error];
    mono = channels == 1;
    if (ok) break;
  }
  if (!ok) {
    if (triesAgain(error)) return;
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_FORMAT,
                error.localizedDescription);
  }
  const bool first = status() == AUD_HOST_STATUS_LOADING;
  if (first && initialState_ != nil) {
    NSDictionary* state =
        [NSPropertyListSerialization propertyListWithData:initialState_
                                                  options:0
                                                   format:nil
                                                    error:&error];
    if (![state isKindOfClass:NSDictionary.class]) {
      return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_STATE,
                  @"The state cannot be read.");
    }
    unit_.fullStateForDocument = state;
  }
  unit_.maximumFramesToRender = frames;
  if (![unit_ allocateRenderResourcesAndReturnError:&error]) {
    if (triesAgain(error)) return;
    return give(AUD_HOST_STATUS_FAILED, AUD_HOST_ERROR_LOAD,
                error.localizedDescription);
  }
  const double tail = unit_.tailTime * rate;
  core_->tailFrames.store(tail < 0                 ? 0
                          : tail < AUD_TAIL_INFINITE ? uint32_t(tail)
                                                     : AUD_TAIL_INFINITE);
  released_ = dispatch_semaphore_create(0);
  core_->setUnit(std::make_shared<AudioUnitSource>(unit_, mono, released_),
                 rate, frames);
  if (!core_->waitUntilTaken(Core::kOfflineHangNs)) {
    return core_->fail(Failure::hangs);
  }
  readLatency();
  if (!first) return;
  initialState_ = nil;
  observe();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    hasSurface_ = unit_.providesUserInterface;
  }
  // The first state is there before anybody can ask for it.
  keepState();
  give(AUD_HOST_STATUS_READY, AUD_HOST_OK, nil);
}

// Takes the unit from the thread of the core; false when it does not let go
// of it.
bool Plugin::letGo() {
  if (released_ == nil) return true;
  core_->setUnit(nullptr, rate_, frames_);
  if (dispatch_semaphore_wait(
          released_, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) != 0) {
    return false;
  }
  released_ = nil;
  return true;
}

void Plugin::observe() {
  std::weak_ptr<Plugin> weak = weak_from_this();
  observer_ = [[AudHostObserver alloc] initWithUnit:unit_ plugin:weak];
  followList();
}

void Plugin::unobserve() {
  [observer_ stop];
  observer_ = nil;
  if (paramToken_ != nullptr) [list_ removeParameterObserver:paramToken_];
  paramToken_ = nullptr;
  list_ = nil;
}

// Observes the parameters the unit has now. A unit may swap them all, e.g.
// with a sound; the ones before then belong to nobody. Every request looks as
// well, so none meets a list whose news is still on its way. [queue_]
void Plugin::followList() {
  if (observer_ == nil) return;
  AUParameterTree* list = unit_.parameterTree;
  if (list == list_) return;
  if (paramToken_ != nullptr) [list_ removeParameterObserver:paramToken_];
  list_ = list;
  std::weak_ptr<Plugin> weak = weak_from_this();
  paramToken_ = [list
      tokenByAddingParameterObserver:^(AUParameterAddress address, AUValue) {
        if (auto self = weak.lock()) self->paramChanged(address);
      }];
  // Nobody has read a list yet.
  if (status() == AUD_HOST_STATUS_LOADING) return;
  {
    // An address or an id may name another parameter now.
    std::lock_guard<std::mutex> lock(mutex_);
    changes_.clear();
    [changed_ removeAllObjects];
  }
  tell(AUD_HOST_EVENT_PARAM_LIST, 0);
}

void Plugin::listChanged() {
  auto self = shared_from_this();
  dispatch_async(queue_, ^{
    self->followList();
  });
}

// ............................................................................
// Failure

// Looks after the unit; a queue that sits in a unit which hangs does not
// hold this up. [global queue]
void Plugin::tick() {
  const int64_t now = nowNs();
  core_->check(now);
  giveUp(now);
  bool keep = false;
  bool tellState = false;
  std::set<AUParameterAddress> changes;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ != AUD_HOST_STATUS_READY) return;
    // Nothing piles up behind a unit that does not come back from a call.
    if (keepAt_ != 0 && now >= keepAt_ && !keeping_) {
      keepAt_ = 0;
      keep = keeping_ = true;
    }
    std::swap(tellState, stateMoved_);
    if (!telling_) {
      changes.swap(changes_);
      telling_ = !changes.empty();
    }
  }
  if (tellState) tell(AUD_HOST_EVENT_STATE, 0);
  auto self = shared_from_this();
  if (!changes.empty()) {
    dispatch_async(queue_, ^{
      self->tellChanges(changes);
      std::lock_guard<std::mutex> lock(self->mutex_);
      self->telling_ = false;
    });
  }
  if (keep) {
    dispatch_async(queue_, ^{
      self->keepState();
      std::lock_guard<std::mutex> lock(self->mutex_);
      self->keeping_ = false;
    });
  }
}

// Answers the requests that waited too long. The plugin stays ready: it may
// still play, and it may come back, e.g. after it loaded something large. Only
// one that never took the rate of the graph has failed, for it is silent.
void Plugin::giveUp(int64_t now) {
  std::set<int64_t> over;
  bool stuck = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [token, by] : open_) {
      if (now >= by) over.insert(token);
    }
    for (int64_t token : over) {
      open_.erase(token);
      answers_[token] = {AUD_HOST_ERROR_HANGS, nil,
                         @"The plugin does not answer."};
    }
    stuck = status_ == AUD_HOST_STATUS_READY && formats_ > 0 &&
            now >= formatBy_;
  }
  if (stuck) core_->fail(Failure::hangs);
  if (over.empty()) return;
  for (int64_t token : over) tell(AUD_HOST_EVENT_ANSWER, token);
  auto self = shared_from_this();
  dispatch_async(dispatch_get_main_queue(), ^{
    // A surface nobody waits for any more must not pop up later.
    if (over.count(self->surfaceToken_) == 0) return;
    self->surfaceToken_ = 0;
    [self->surface_ close];
    self->surface_ = nil;
  });
}

void Plugin::invalidated() { core_->fail(Failure::ended); }

void Plugin::failed(Failure failure) {
  const bool hangs = failure == Failure::hangs;
  give(AUD_HOST_STATUS_FAILED,
       hangs ? AUD_HOST_ERROR_HANGS : AUD_HOST_ERROR_ENDED,
       hangs ? @"The plugin does not answer." : @"The plugin ended.");
  auto self = shared_from_this();
  dispatch_async(dispatch_get_main_queue(), ^{
    [self->surface_ close];
  });
}

void Plugin::give(int32_t status, int32_t code, NSString* message) {
  std::map<int64_t, int64_t> open;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // Refused, failed and closed are final.
    if (status_ != AUD_HOST_STATUS_LOADING &&
        status_ != AUD_HOST_STATUS_READY) {
      return;
    }
    status_ = status;
    error_ = {code, nil, message};
    if (status != AUD_HOST_STATUS_READY) open.swap(open_);
    for (const auto& request : open) {
      answers_[request.first] = {code, nil, message};
    }
  }
  tell(AUD_HOST_EVENT_STATUS, status);
  for (const auto& request : open) tell(AUD_HOST_EVENT_ANSWER, request.first);
}

void Plugin::tell(int32_t event, int64_t value) {
  std::lock_guard<std::recursive_mutex> lock(listenerMutex_);
  if (listener_ != nullptr) listener_(user_, event, value);
}

// ............................................................................
// What Dart reads

int32_t Plugin::status() {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

Answer Plugin::error() {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

int32_t Plugin::latency() {
  std::lock_guard<std::mutex> lock(mutex_);
  return latency_;
}

bool Plugin::hasSurface() {
  std::lock_guard<std::mutex> lock(mutex_);
  return hasSurface_;
}

Answer Plugin::lastState() {
  std::lock_guard<std::mutex> lock(mutex_);
  return {AUD_HOST_OK, lastState_, nil};
}

// ............................................................................
// Requests

bool Plugin::request(int64_t token, int64_t limitNs) {
  Answer refusal;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ == AUD_HOST_STATUS_READY) {
      open_[token] = nowNs() + limitNs;
      return true;
    }
    refusal = {error_.code == AUD_HOST_OK ? AUD_HOST_ERROR_CLOSED
                                          : error_.code,
               nil, error_.message ?: @"The plugin is not ready."};
    answers_[token] = refusal;
  }
  tell(AUD_HOST_EVENT_ANSWER, token);
  return false;
}

void Plugin::answer(int64_t token, Answer answer) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // The plugin failed or closed meanwhile, or took too long, which was the
    // answer.
    if (open_.erase(token) == 0) return;
    answers_[token] = answer;
  }
  tell(AUD_HOST_EVENT_ANSWER, token);
}

bool Plugin::waits(int64_t token) {
  std::lock_guard<std::mutex> lock(mutex_);
  return open_.count(token) > 0;
}

void Plugin::run(int64_t token, void (^work)()) {
  auto self = shared_from_this();
  dispatch_async(queue_, ^{
    if (self->waits(token)) work();
  });
}

Answer Plugin::takeAnswer(int64_t token) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = answers_.find(token);
  if (it == answers_.end()) return {AUD_HOST_ERROR_CLOSED, nil, nil};
  Answer answer = it->second;
  answers_.erase(it);
  return answer;
}

// ............................................................................
// State

// A unit that ended gives none, nor does one that macOS cut off because it did
// not come back: what was kept before is no answer for it. [queue_]
int32_t Plugin::keepState() {
  const int64_t start = nowNs();
  NSDictionary* state = unit_.fullStateForDocument;
  // What a unit answers whose process is gone.
  if (state.count == 0) return AUD_HOST_ERROR_ENDED;
  NSData* bytes = [NSPropertyListSerialization
      dataWithPropertyList:state
                    format:NSPropertyListBinaryFormat_v1_0
                   options:0
                     error:nil];
  std::lock_guard<std::mutex> lock(mutex_);
  if (bytes != nil) lastState_ = bytes;
  keptAt_ = nowNs();
  keepTook_ = keptAt_ - start;
  return bytes != nil ? AUD_HOST_OK : AUD_HOST_ERROR_STATE;
}

// Notes the change; tick() tells of it, once for the several keys that a unit
// announces.
void Plugin::stateChanged() {
  std::lock_guard<std::mutex> lock(mutex_);
  stateMoved_ = true;
  keepSoon();
}

// The state has to be read again, but not all the time: a parameter may move
// for hours, and the state of some plugins takes long. Under mutex_.
void Plugin::keepSoon() {
  if (keepAt_ != 0) return;
  keepAt_ = std::max(nowNs() + kSettleNs,
                     keptAt_ + std::max(kKeepNs, keepTook_ * kKeepRest));
}

void Plugin::save(int64_t token) {
  if (!request(token, answerNs)) return;
  auto self = shared_from_this();
  run(token, ^{
    const int32_t code = self->keepState();
    if (code == AUD_HOST_OK) return self->answer(token, self->lastState());
    self->answer(token, {code, nil,
                         code == AUD_HOST_ERROR_ENDED
                             ? @"The plugin ended."
                             : @"The plugin gives no state that can be kept."});
  });
}

void Plugin::restore(int64_t token, NSData* state) {
  if (!request(token, longAnswerNs)) return;
  auto self = shared_from_this();
  run(token, ^{
    NSDictionary* full =
        [NSPropertyListSerialization propertyListWithData:state
                                                  options:0
                                                   format:nil
                                                    error:nil];
    if (![full isKindOfClass:NSDictionary.class]) {
      return self->answer(token, {AUD_HOST_ERROR_STATE, nil,
                                  @"The state cannot be read."});
    }
    self->unit_.fullStateForDocument = full;
    self->keepState();
    self->answer(token, {});
  });
}

void Plugin::latencyChanged() {
  auto self = shared_from_this();
  dispatch_async(queue_, ^{
    self->readLatency();
  });
}

// [queue_]
void Plugin::readLatency() {
  const auto frames = static_cast<int32_t>(std::lround(unit_.latency * rate_));
  std::lock_guard<std::mutex> lock(mutex_);
  latency_ = frames;
}

// ............................................................................
// Parameters

AUParameter* Plugin::paramOf(NSString* id) {
  NSObject* named = [list_ valueForKeyPath:id];
  return [named isKindOfClass:AUParameter.class] ? (AUParameter*)named : nil;
}

void Plugin::params(int64_t token, int32_t first, int32_t count) {
  if (!request(token, answerNs)) return;
  auto self = shared_from_this();
  run(token, ^{
    self->followList();
    NSArray<AUParameter*>* all = self->list_.allParameters;
    const auto total = static_cast<int32_t>(all.count);
    NSMutableArray* items = [NSMutableArray array];
    for (int32_t i = std::max(0, first); i < std::min(total, first + count);
         ++i) {
      [items addObject:describe(all[(NSUInteger)i])];
    }
    self->answer(token,
                 {AUD_HOST_OK,
                  json(@{@"total" : @(total), @"params" : items}), nil});
  });
}

void Plugin::setParam(int64_t token, NSString* id, double position) {
  if (!request(token, answerNs)) return;
  auto self = shared_from_this();
  run(token, ^{
    self->followList();
    AUParameter* param = nil;
    // A key path that names nothing throws.
    @try {
      param = self->paramOf(id);
    } @catch (NSException*) {
    }
    if (param == nil) {
      return self->answer(token, {AUD_HOST_ERROR_PARAM, nil,
                                  @"The plugin has no such parameter."});
    }
    [param setValue:valueAt(param, position) originator:self->paramToken_];
    {
      // The own observer does not hear it, but the state is another one.
      std::lock_guard<std::mutex> lock(self->mutex_);
      self->keepSoon();
    }
    self->answer(token, {});
  });
}

// Notes the change; tick() tells of all of them together, so a parameter that
// moves all the time does not flood anybody.
void Plugin::paramChanged(AUParameterAddress address) {
  std::lock_guard<std::mutex> lock(mutex_);
  changes_.insert(address);
  keepSoon();
}

// [queue_]
void Plugin::tellChanges(const std::set<AUParameterAddress>& changes) {
  // Asks the plugin for its words before it takes the lock.
  AUParameterTree* list = list_;
  followList();
  if (list != list_) return;  // the changes of parameters that are gone
  NSMutableDictionary* described = [NSMutableDictionary dictionary];
  for (AUParameterAddress address : changes) {
    AUParameter* param = [list parameterWithAddress:address];
    if (param != nil) described[param.keyPath] = describe(param);
  }
  bool first = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    first = changed_.count == 0 && described.count > 0;
    [changed_ addEntriesFromDictionary:described];
  }
  // Until they are taken, further ones join them without another call.
  if (first) tell(AUD_HOST_EVENT_PARAMS, 0);
}

Answer Plugin::takeChanges() {
  std::lock_guard<std::mutex> lock(mutex_);
  NSArray* params = changed_.allValues;
  [changed_ removeAllObjects];
  return {AUD_HOST_OK, json(@{@"params" : params}), nil};
}

// ............................................................................
// Surface

void Plugin::showSurface(int64_t token, NSString* title) {
  if (!request(token, longAnswerNs)) return;
  auto self = shared_from_this();
  std::weak_ptr<Plugin> weak = self;
  run(token, ^{
    AUAudioUnit* unit = self->unit_;
    dispatch_async(dispatch_get_main_queue(), ^{
      if (!self->waits(token)) return;
      NSString* above = title
          ?: unit.audioUnitShortName ?: unit.audioUnitName ?: @"";
      if (self->surface_ != nil) {
        [self->surface_ raise:above];
        return self->answer(token, {});
      }
      self->surfaceToken_ = token;
      self->surface_ = [AudHostSurface show:unit
          title:above
          done:^(BOOL shown, NSString* message) {
            auto strong = weak.lock();
            if (strong == nullptr) return;
            // Another one may be on its way after this was given up.
            if (strong->surfaceToken_ == token) {
              strong->surfaceToken_ = 0;
              if (!shown) strong->surface_ = nil;
            }
            strong->answer(token, {shown ? AUD_HOST_OK : AUD_HOST_ERROR_SURFACE,
                                   nil, message});
          }
          changed:^(BOOL shown) {
            auto strong = weak.lock();
            if (strong == nullptr) return;
            if (!shown) strong->surface_ = nil;
            strong->surfaceChanged(shown);
          }];
    });
  });
}

void Plugin::closeSurface(int64_t token) {
  if (!request(token, answerNs)) return;
  auto self = shared_from_this();
  dispatch_async(dispatch_get_main_queue(), ^{
    if (!self->waits(token)) return;
    [self->surface_ close];
    self->answer(token, {});
  });
}

void Plugin::surfaceChanged(bool shown) {
  tell(AUD_HOST_EVENT_SURFACE, shown ? 1 : 0);
}

}  // namespace aud_host
