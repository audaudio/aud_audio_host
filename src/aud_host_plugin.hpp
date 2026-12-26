// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A loaded audio unit: everything about it but its render call, which is the
// core's. Whatever may take long runs on a queue of the plugin, so neither
// the caller nor the audio waits for it.

#ifndef AUD_HOST_PLUGIN_HPP
#define AUD_HOST_PLUGIN_HPP

#import <AudioToolbox/AudioToolbox.h>
#import <Foundation/Foundation.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>

#include "aud_audio_host.h"
#include "aud_host_core.hpp"

@class AudHostSurface;

namespace aud_host {

// The id of an audio unit, e.g. "aumu:test:AudT": its type, subtype and
// maker; a code with a character that does not print is written as 0x and
// eight digits.
NSString* idOf(const AudioComponentDescription& description);
// The description an id names; false for text that is no id.
bool descriptionOf(NSString* id, AudioComponentDescription* out);

// What a load came to. An error counts even when a unit comes with it: after
// a refused warning macOS hands over one that is silent.
int32_t loadCode(NSError* error, bool hasUnit);

// Whether a load only met a process of the system that was just ending: the
// one that holds all units of version 2 goes with the last of them and takes
// the load of the next one along. Another try works.
bool lostHelper(NSError* error);

// Loads a unit out of process. Replaced by tests.
using Loader = void (^)(AudioComponentDescription,
                        void (^)(AUAudioUnit*, NSError*));
extern Loader loader;

// How long a plugin may take for a request, and for one that may load much: a
// state it is given, or its surface. The first is shorter than the 10 seconds
// after which macOS cuts off a unit that does not come back from a call, so an
// app hears of it while the plugin still plays. Counted from the request on, so one that
// waits behind another is answered as well. Replaced by tests.
extern std::atomic<int64_t> answerNs;
extern std::atomic<int64_t> longAnswerNs;

// An answer to a request.
struct Answer {
  int32_t code = AUD_HOST_OK;
  NSData* data = nil;
  NSString* message = nil;
  void moveTo(AudHostBytes* out);
};

class Plugin : public std::enable_shared_from_this<Plugin> {
 public:
  Plugin(NSString* id, NSData* state, AudHostListener listener, void* user);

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
  void restore(int64_t token, NSData* state);
  void params(int64_t token, int32_t first, int32_t count);
  void setParam(int64_t token, NSString* id, double position);
  void showSurface(int64_t token, NSString* title);
  void closeSurface(int64_t token);
  Answer takeAnswer(int64_t token);
  Answer takeChanges();

  // What the observers of the unit tell. [any thread]
  void stateChanged();
  void latencyChanged();
  void listChanged();
  void surfaceChanged(bool shown);
  void invalidated();

 private:
  void attempt(const AudioComponentDescription& description);
  bool triesAgain(NSError* error);
  void loaded(AUAudioUnit* unit, NSError* error);
  void configure();
  void prepare(double rate, uint32_t frames);
  bool letGo();
  void observe();
  void unobserve();
  void followList();
  void tick();
  void readLatency();
  // Reads the state and keeps it; why there is none if so.
  int32_t keepState();
  void keepSoon();
  void paramChanged(AUParameterAddress address);
  void tellChanges(const std::set<AUParameterAddress>& changes);
  AUParameter* paramOf(NSString* id);
  void failed(Failure failure);
  void give(int32_t status, int32_t code, NSString* message);
  void tell(int32_t event, int64_t value);
  // Notes a request, which gets an answer after `limitNs` at the latest; false
  // when the plugin cannot take one, which is the answer then.
  bool request(int64_t token, int64_t limitNs);
  // Runs a request on the queue, unless it was given up while it waited there.
  void run(int64_t token, void (^work)());
  bool waits(int64_t token);
  void giveUp(int64_t now);
  void answer(int64_t token, Answer answer);

  const std::shared_ptr<Core> core_;
  NSString* const id_;
  dispatch_queue_t queue_;
  dispatch_source_t timer_ = nil;

  // [queue_]
  AUAudioUnit* unit_ = nil;
  int attempts_ = 1;
  NSData* initialState_;
  id observer_ = nil;
  AUParameterTree* list_ = nil;  // the one that is observed
  AUParameterObserverToken paramToken_ = nullptr;
  dispatch_semaphore_t released_ = nil;
  double rate_ = 0;
  uint32_t frames_ = 0;

  // [main]
  AudHostSurface* surface_ = nil;
  int64_t surfaceToken_ = 0;  // the request while the surface is on its way

  std::mutex mutex_;
  int32_t status_ = AUD_HOST_STATUS_LOADING;
  Answer error_;
  int32_t latency_ = 0;
  bool hasSurface_ = false;
  NSData* lastState_;
  int64_t keepAt_ = 0;   // when to read the state again; 0: no need
  int64_t keptAt_ = 0;
  int64_t keepTook_ = 0;
  std::map<int64_t, int64_t> open_;  // the requests, and when they are over
  int formats_ = 0;                  // rates the unit has not yet taken
  int64_t formatBy_ = 0;             // when it has to have
  // Whether these wait on the queue: once is enough.
  bool keeping_ = false;
  bool telling_ = false;
  std::unordered_map<int64_t, Answer> answers_;
  bool stateMoved_ = false;
  std::set<AUParameterAddress> changes_;         // since the last tick
  NSMutableDictionary* const changed_ = [NSMutableDictionary dictionary];

  // Held while the listener runs, so that close() waits for it.
  std::recursive_mutex listenerMutex_;
  AudHostListener listener_;
  void* const user_;
};

// A parameter as Dart gets it: id, name, unit, text, position, steps.
NSDictionary* describe(AUParameter* param);
// The place of a value from 0 to 1, and the value at a place.
double positionOf(AUParameter* param, AUValue value);
AUValue valueAt(AUParameter* param, double position);

// The installed instruments, as the catalog lists them.
NSArray<NSDictionary*>* installed();

}  // namespace aud_host

// The window or sheet with the surface of a unit. [main]
@interface AudHostSurface : NSObject
// Shows the surface; `done` gets whether it appeared, `changed` whether it
// is there, also when a person closes it.
+ (instancetype)show:(AUAudioUnit*)unit
               title:(NSString*)title
                done:(void (^)(BOOL shown, NSString* message))done
             changed:(void (^)(BOOL shown))changed;
// Brings the surface to the front, under `title`. One the plugin still makes
// appears under it.
- (void)raise:(NSString*)title;
- (void)close;
@end

#endif  // AUD_HOST_PLUGIN_HPP
