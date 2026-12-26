// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The host with real plugins: the instrument of test/unit, which has to be
// registered, and those of the system. A thread with the clock and the
// priority of an audio device renders them, without a device. The main thread
// runs its loop, as in an app; the tests run beside it.

#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <string>
#include <vector>

#include "../aud_test.hpp"
#include "../fake_unit.hpp"
#include "aud_audio_host.h"
#include "aud_host_plugin.hpp"

using namespace aud_host;

namespace {

constexpr uint32_t kFrames = 128;
constexpr double kRate = 48000;
constexpr int64_t kBlockNs = 2'666'667;
constexpr const char* kTest = "aumu:test:AudT";
constexpr const char* kSampler = "aumu:samp:appl";
constexpr const char* kDls = "aumu:dls :appl";

const AudNodeDescriptor* type = nullptr;

// A hosted plugin as Dart sees it.
struct Hosted {
  AudHostPlugin* plugin;
  std::mutex mutex;
  std::vector<std::pair<int32_t, int64_t>> events;
  int64_t failedAt = 0;
  int64_t token = 0;

  explicit Hosted(const char* id, NSData* state = nil) {
    plugin = aud_host_plugin_create(
        id, static_cast<const uint8_t*>(state.bytes), state.length,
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
  bool becomes(int32_t wanted, double seconds = 10) {
    const int64_t start = nowNs();
    const bool did = eventually([&] { return status() == wanted; }, seconds);
    if (!did) {
      AudHostBytes bytes;
      aud_host_plugin_error(plugin, &bytes);
      std::printf("  status %d after %lld ms, error %d: %s\n", status(),
                  (nowNs() - start) / 1000000, bytes.code,
                  bytes.message == nullptr ? "" : bytes.message);
      aud_host_free_bytes(&bytes);
    }
    return did;
  }
  int count(int32_t event, int64_t value) {
    std::lock_guard<std::mutex> lock(mutex);
    return (int)std::count(events.begin(), events.end(),
                           std::make_pair(event, value));
  }
  int32_t errorCode() {
    AudHostBytes bytes;
    aud_host_plugin_error(plugin, &bytes);
    const int32_t code = bytes.code;
    aud_host_free_bytes(&bytes);
    return code;
  }
  template <typename Request>
  std::pair<int32_t, NSData*> ask(Request request, double seconds = 5) {
    const int64_t mine = ++token;
    request(plugin, mine);
    AUD_CHECK(eventually(
        [&] { return count(AUD_HOST_EVENT_ANSWER, mine) == 1; }, seconds));
    AudHostBytes bytes;
    aud_host_plugin_take_answer(plugin, mine, &bytes);
    NSData* data = [NSData dataWithBytes:bytes.data length:bytes.size];
    const int32_t code = bytes.code;
    aud_host_free_bytes(&bytes);
    return {code, data};
  }
};

// The nodes of one graph, rendered block by block or by a device's clock.
struct Graph {
  AudHostApi api{};
  std::vector<void*> nodes;
  std::vector<std::vector<uint32_t>> words;
  std::vector<std::vector<float>> last;
  std::vector<int> silentBlocks;
  int64_t position = 0;
  int64_t longest = 0;  // of all callbacks
  int late = 0;         // callbacks longer than the block

  Graph() {
    api.struct_size = sizeof(AudHostApi);
    api.abi_major = AUD_ABI_VERSION_MAJOR;
    api.abi_minor = AUD_ABI_VERSION_MINOR;
    api.host = this;
    api.register_node_type = [](void*, const AudNodeDescriptor* d) {
      type = d;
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
    AudPrepareInfo info{};
    info.struct_size = sizeof(info);
    info.sample_rate = kRate;
    info.max_frames = 512;
    type->vtable->prepare(node, &info);
    const auto number = std::to_string(aud_host_plugin_number(hosted.plugin));
    AUD_CHECK(type->vtable->set_string(node, 0, number.c_str()) == AUD_OK);
    nodes.push_back(node);
    words.emplace_back();
    last.emplace_back(kFrames * 2);
    silentBlocks.push_back(0);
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
      context.sample_rate = kRate;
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
  // Plays for `seconds` by the clock; `at` runs before each block.
  template <typename At>
  void play(double seconds, At at) {
    const int blocks = int(seconds * kRate / kFrames);
    onAudioThread(kBlockNs, [&] {
      mach_timebase_info_data_t t;
      mach_timebase_info(&t);
      const int64_t begin = nowNs();
      for (int i = 0; i < blocks; ++i) {
        const int64_t due = begin + i * kBlockNs;
        mach_wait_until(uint64_t(due) * t.denom / t.numer);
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

constexpr uint32_t kNote = 0x20904564;  // A4
uint32_t noteOn(int note) { return 0x20900064 | uint32_t(note) << 8; }

// A sampler and plugins of the test unit play; `faults` of these get a note
// that ends or stops them. The sampler has to play on.
void faultBeside(int note, int faults, const char* healthyId) {
  Hosted healthy(healthyId);
  std::vector<std::unique_ptr<Hosted>> units;
  Graph graph;
  // The ones that fail come first, where they could take the time of others.
  for (int i = 0; i < 2; ++i) {
    units.push_back(std::make_unique<Hosted>(kTest));
    graph.add(*units.back());
  }
  graph.add(healthy);
  AUD_CHECK(healthy.becomes(AUD_HOST_STATUS_READY));
  for (auto& unit : units) AUD_CHECK(unit->becomes(AUD_HOST_STATUS_READY));
  int64_t faultAt = 0;
  int worst = 0;
  graph.play(2.5, [&](int block) {
    // New notes twice a second, so that even a short sound does not end.
    if (block % 187 == 0) {
      for (auto& words : graph.words) words = {noteOn(48 + block / 187)};
    }
    if (block == 375) {
      faultAt = nowNs();
      for (int i = 0; i < faults; ++i) graph.words[size_t(i)] = {noteOn(note)};
    }
    if (block > 60) worst = std::max(worst, graph.silentBlocks[2]);
  });
  std::printf("  note %d, %d at once: longest callback %lld us, late %d, "
              "silent blocks of the healthy one %d",
              note, faults, graph.longest / 1000, graph.late, worst);
  AUD_CHECK(graph.late == 0);
  AUD_CHECK(worst == 0);
  AUD_CHECK(healthy.status() == AUD_HOST_STATUS_READY);
  // A crash takes both, as they share a process; a hang only the one that
  // hangs.
  const int failing = note == 1 ? 2 : faults;
  if (failing == 1) AUD_CHECK(units[1]->status() == AUD_HOST_STATUS_READY);
  for (int i = 0; i < failing; ++i) {
    auto& unit = units[size_t(i)];
    AUD_CHECK(unit->becomes(AUD_HOST_STATUS_FAILED, 1));
    std::lock_guard<std::mutex> lock(unit->mutex);
    std::printf(", news after %lld ms", (unit->failedAt - faultAt) / 1000000);
    AUD_CHECK(unit->failedAt - faultAt < 1'000'000'000);
  }
  std::printf("\n");
  AUD_CHECK(units[0]->errorCode() ==
            (note == 1 ? AUD_HOST_ERROR_ENDED : AUD_HOST_ERROR_HANGS));
}

}  // namespace

AUD_TEST(a_note_sounds_at_its_frame_and_the_latency_of_the_plugin) {
  // What the plugin does without the host.
  NSMutableArray<AUAudioUnit*>* units = [NSMutableArray array];
  AudioComponentDescription d;
  AUD_CHECK(descriptionOf(@(kTest), &d));
  dispatch_semaphore_t loaded = dispatch_semaphore_create(0);
  loader(d, ^(AUAudioUnit* unit, NSError*) {
    if (unit != nil) [units addObject:unit];
    dispatch_semaphore_signal(loaded);
  });
  dispatch_semaphore_wait(loaded, DISPATCH_TIME_FOREVER);
  AUD_CHECK(units.count == 1);
  AUAudioUnit* alone = units.firstObject;
  AVAudioFormat* format =
      [[AVAudioFormat alloc] initStandardFormatWithSampleRate:kRate channels:2];
  [alone.outputBusses[0] setFormat:format error:nil];
  [alone allocateRenderResourcesAndReturnError:nil];
  const uint8_t bytes[3] = {0x90, 69, 100};
  alone.scheduleMIDIEventBlock(37, 0, 3, bytes);
  AVAudioPCMBuffer* buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format
                                                           frameCapacity:512];
  buffer.frameLength = 512;
  AudioTimeStamp time{};
  time.mFlags = kAudioTimeStampSampleTimeValid;
  AudioUnitRenderActionFlags flags = 0;
  alone.renderBlock(&flags, &time, 512, 0, buffer.mutableAudioBufferList, nil);
  int expected = 0;
  while (expected < 511 && buffer.floatChannelData[0][expected] == 0) {
    ++expected;
  }

  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  AUD_CHECK(aud_host_plugin_latency(hosted.plugin) == 64);
  graph.words[0] = {kNote};
  std::vector<float> all;
  for (int i = 0; i < 4; ++i) {
    graph.render(AUD_PROCESS_OFFLINE, 37);
    all.insert(all.end(), graph.last[0].begin(),
               graph.last[0].begin() + kFrames);
  }
  int first = 0;
  while (first < 511 && all[size_t(first)] == 0) ++first;
  // The sine starts at zero, so the first frame that is not is one later.
  std::printf("  first frame: %d alone, %d hosted\n", expected, first);
  AUD_CHECK(first == expected);
  AUD_CHECK(first == 37 + 64 + 1);
}

AUD_TEST(a_crash_leaves_the_others_playing) { faultBeside(1, 1, kSampler); }
AUD_TEST(a_hang_leaves_the_others_playing) { faultBeside(2, 1, kSampler); }
AUD_TEST(two_hangs_leave_the_others_playing) { faultBeside(2, 2, kDls); }

AUD_TEST(a_plugin_loads_beside_one_that_plays) {
  Hosted playing(kDls);
  Graph graph;
  graph.add(playing);
  AUD_CHECK(playing.becomes(AUD_HOST_STATUS_READY));
  std::atomic<bool> done{false};
  std::thread loads([&] {
    for (int i = 0; i < 3; ++i) {
      Hosted other(kTest);
      Graph elsewhere;
      elsewhere.add(other);
      AUD_CHECK(other.becomes(AUD_HOST_STATUS_READY));
    }
    done = true;
  });
  int worst = 0;
  graph.play(1.5, [&](int block) {
    if (block % 187 == 0) graph.words[0] = {noteOn(60)};
    if (block > 60) worst = std::max(worst, graph.silentBlocks[0]);
  });
  loads.join();
  AUD_CHECK(done && graph.late == 0 && worst == 0);
}

AUD_TEST(a_refused_warning_is_a_case_of_its_own) {
  // macOS answers with an error and still hands over a unit.
  Loader real = loader;
  __block int asked = 0;
  loader = ^(AudioComponentDescription d, void (^done)(AUAudioUnit*, NSError*)) {
    asked += 1;
    if (asked > 1) return real(d, done);
    real(d, ^(AUAudioUnit* unit, NSError*) {
      done(unit, [NSError errorWithDomain:NSOSStatusErrorDomain
                                     code:-128
                                 userInfo:nil]);
    });
  };
  {
    Hosted refused(kTest);
    Graph graph;
    graph.add(refused);
    AUD_CHECK(refused.becomes(AUD_HOST_STATUS_REFUSED));
    AUD_CHECK(refused.errorCode() == AUD_HOST_ERROR_REFUSED);
    AUD_CHECK(refused.ask([](auto* p, int64_t t) {
                       aud_host_plugin_save(p, t);
                     }).first == AUD_HOST_ERROR_REFUSED);
    // Trying again is creating it anew, which asks again.
    Hosted again(kTest);
    graph.add(again);
    AUD_CHECK(again.becomes(AUD_HOST_STATUS_READY));
    AUD_CHECK(asked == 2);
  }
  loader = real;
  NSError* inner = [NSError errorWithDomain:NSOSStatusErrorDomain
                                       code:-128
                                   userInfo:nil];
  NSError* outer = [NSError errorWithDomain:@"x"
                                       code:1
                                   userInfo:@{NSUnderlyingErrorKey : inner}];
  AUD_CHECK(loadCode(outer, true) == AUD_HOST_ERROR_REFUSED);
  AUD_CHECK(loadCode([NSError errorWithDomain:@"x" code:1 userInfo:nil],
                     true) == AUD_HOST_ERROR_LOAD);
  AUD_CHECK(loadCode(nil, false) == AUD_HOST_ERROR_LOAD);
}

AUD_TEST(a_plugin_that_hangs_while_the_rate_changes_is_reported) {
  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  graph.words[0] = {noteOn(2)};
  graph.render();
  AudPrepareInfo info{};
  info.struct_size = sizeof(info);
  info.sample_rate = 44100;
  info.max_frames = 512;
  type->vtable->prepare(graph.nodes[0], &info);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_FAILED, 1.5));
  AUD_CHECK(hosted.errorCode() == AUD_HOST_ERROR_HANGS);
}

namespace {

AUParameter* paramOf(AUValue low, AUValue high, AUValue value,
                     AudioUnitParameterUnit unit, AudioUnitParameterOptions more,
                     NSString* name = @"P") {
  AUParameter* param = [AUParameterTree
      createParameterWithIdentifier:@"p"
                               name:name
                            address:1
                                min:low
                                max:high
                               unit:unit
                           unitName:nil
                              flags:kAudioUnitParameterFlag_IsReadable |
                                    kAudioUnitParameterFlag_IsWritable | more
                       valueStrings:nil
                dependentParameters:nil];
  static NSMutableArray* trees = [NSMutableArray array];
  [trees addObject:[AUParameterTree createTreeWithChildren:@[ param ]]];
  param.value = value;
  return param;
}

NSDictionary* dictionaryOf(NSData* data) {
  return [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
}

}  // namespace

AUD_TEST(a_parameter_that_is_no_number_can_still_be_told) {
  const AUValue inf = INFINITY;
  const AUValue most = std::numeric_limits<AUValue>::max();
  const AudioUnitParameterUnit units[] = {kAudioUnitParameterUnit_Generic,
                                          kAudioUnitParameterUnit_Indexed};
  for (const auto [low, high] :
       {std::pair<AUValue, AUValue>{0, 1}, {1, 100}, {-inf, inf}, {0, inf},
        {-inf, 0}, {1, inf}, {NAN, 1}, {0, NAN}, {-most, most}, {1, 1}}) {
    for (AUValue value : {AUValue(0.5), AUValue(NAN), inf, -inf}) {
      for (AudioUnitParameterUnit unit : units) {
        for (AudioUnitParameterOptions scale :
             {0u, unsigned(kAudioUnitParameterFlag_DisplayLogarithmic)}) {
          AUParameter* param = paramOf(low, high, value, unit, scale);
          NSDictionary* told = describe(param);
          const double at = [told[@"position"] doubleValue];
          AUD_CHECK(std::isfinite(at) && at >= 0 && at <= 1);
          AUD_CHECK([told[@"steps"] intValue] >= 0);
          AUD_CHECK([NSJSONSerialization isValidJSONObject:told]);
          for (double to : {0.0, 0.5, 1.0}) {
            const AUValue set = valueAt(param, to);
            // Without a usable range it stays where it is.
            AUD_CHECK(std::isfinite(set) || !std::isfinite(param.value));
          }
        }
      }
    }
  }
  AUD_CHECK(std::isfinite(valueAt(paramOf(0, 1, 0.5, units[0], 0), NAN)));
  // Half a character in a name.
  const unichar half[] = {'a', 0xD800, 'b'};
  NSDictionary* told = describe(paramOf(
      0, 1, 0, units[0], 0, [NSString stringWithCharacters:half length:3]));
  AUD_CHECK([NSJSONSerialization dataWithJSONObject:told
                                            options:0
                                              error:nil] != nil);
  AUD_CHECK([told[@"name"] isEqualToString:@"a\uFFFDb"]);
  NSString* piano = @"\U0001F3B9 1";
  AUD_CHECK([describe(paramOf(0, 1, 0, units[0], 0, piano))[@"name"]
      isEqualToString:piano]);
}

AUD_TEST(a_plugin_may_swap_its_list_of_parameters) {
  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  const auto list = [&] {
    return dictionaryOf(hosted.ask([](auto* p, int64_t t) {
                               aud_host_plugin_params(p, t, 0, 64);
                             }).second);
  };
  const auto set = [&](const char* id, double position) {
    return hosted.ask([=](auto* p, int64_t t) {
                   aud_host_plugin_set_param(p, t, id, position);
                 }).first;
  };
  // The ids of the parameters that changed otherwise than by set().
  const auto changed = [&] {
    AudHostBytes bytes;
    aud_host_plugin_take_changes(hosted.plugin, &bytes);
    NSData* data = [NSData dataWithBytes:bytes.data length:bytes.size];
    aud_host_free_bytes(&bytes);
    return [dictionaryOf(data)[@"params"] valueForKey:@"id"];
  };
  AUD_CHECK([list()[@"total"] intValue] == 130);
  AUD_CHECK(hosted.count(AUD_HOST_EVENT_PARAM_LIST, 0) == 0);
  for (int round = 1; round <= 2; ++round) {
    graph.words[0] = {noteOn(4)};
    graph.render();
    AUD_CHECK(eventually(
        [&] { return hosted.count(AUD_HOST_EVENT_PARAM_LIST, 0) == round; }));
    const bool other = round == 1;
    AUD_CHECK([list()[@"total"] intValue] == (other ? 3 : 130));
    (void)changed();
    // The first of the other list moves its second.
    AUD_CHECK(set(other ? "other0" : "g0.p1", 0.4) == AUD_HOST_OK);
    AUD_CHECK(set(other ? "g0.p1" : "other0", 0.4) == AUD_HOST_ERROR_PARAM);
    NSMutableSet* heard = [NSMutableSet set];
    NSString* wanted = other ? @"other1" : @"g0.p0";
    AUD_CHECK(eventually([&] {
      [heard addObjectsFromArray:changed()];
      return bool([heard containsObject:wanted]);
    }));
    AUD_CHECK(![heard containsObject:other ? @"other0" : @"g0.p1"]);
  }
  // A plugin that keeps its list tells of none.
  Hosted steady(kSampler);
  graph.add(steady);
  AUD_CHECK(steady.becomes(AUD_HOST_STATUS_READY));
  for (int i = 0; i < 3; ++i) {
    steady.ask([](auto* p, int64_t t) { aud_host_plugin_params(p, t, 0, 9); });
  }
  AUD_CHECK(steady.count(AUD_HOST_EVENT_PARAM_LIST, 0) == 0);
}

AUD_TEST(a_plugin_that_answers_nothing_holds_up_nobody) {
  const int64_t limit = answerNs, longLimit = longAnswerNs;
  answerNs = 500'000'000;
  longAnswerNs = 1'000'000'000;
  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  const NSUInteger stateSize =
      hosted.ask([](auto* p, int64_t t) { aud_host_plugin_save(p, t); })
          .second.length;
  AUD_CHECK(stateSize > 3 * 1024 * 1024);
  // Plays while the plugin answers nothing for three seconds.
  std::atomic<bool> hangs{false};
  int silent = 0;
  std::thread audio([&] {
    graph.play(4.5, [&](int block) {
      if (block % 187 == 0) graph.words[0] = {noteOn(60 + block / 187)};
      if (block == 100) graph.words[0] = {noteOn(5)};
      if (block == 120) hangs = true;
      if (block > 60) silent = std::max(silent, graph.silentBlocks[0]);
    });
  });
  AUD_CHECK(eventually([&] { return hangs.load(); }));
  const int64_t start = nowNs();
  const int64_t first = hosted.token + 1;
  aud_host_plugin_save(hosted.plugin, first);
  aud_host_plugin_params(hosted.plugin, first + 1, 0, 64);
  aud_host_plugin_set_param(hosted.plugin, first + 2, "g0.p5", 0.75);
  aud_host_plugin_show_surface(hosted.plugin, first + 3, nullptr);
  const uint8_t none = 0;
  aud_host_plugin_restore(hosted.plugin, first + 4, &none, 1);
  hosted.token += 5;
  const auto answered = [&](int64_t token) {
    return hosted.count(AUD_HOST_EVENT_ANSWER, token) == 1;
  };
  AUD_CHECK(eventually(
      [&] { return answered(first) && answered(first + 1) && answered(first + 2); },
      0.9));
  AUD_CHECK(eventually(
      [&] { return answered(first + 3) && answered(first + 4); }, 0.7));
  std::printf("  answered after %lld ms", (nowNs() - start) / 1000000);
  for (int i = 0; i < 5; ++i) {
    AudHostBytes bytes;
    aud_host_plugin_take_answer(hosted.plugin, first + i, &bytes);
    AUD_CHECK(bytes.code == AUD_HOST_ERROR_HANGS && bytes.size == 0);
    aud_host_free_bytes(&bytes);
  }
  // It still plays, so it is still ready, and its last state is there.
  AUD_CHECK(hosted.status() == AUD_HOST_STATUS_READY);
  AudHostBytes last;
  aud_host_plugin_last_state(hosted.plugin, &last);
  AUD_CHECK(last.size == stateSize);
  aud_host_free_bytes(&last);
  // Once it is back it answers again, and what was given up is not done.
  std::this_thread::sleep_for(std::chrono::milliseconds(2300));
  NSDictionary* list = dictionaryOf(hosted.ask([](auto* p, int64_t t) {
                                           aud_host_plugin_params(p, t, 5, 1);
                                         }).second);
  AUD_CHECK([list[@"params"][0][@"position"] doubleValue] == 0);
  AUD_CHECK(hosted.ask([](auto* p, int64_t t) { aud_host_plugin_save(p, t); })
                .first == AUD_HOST_OK);
  AUD_CHECK(hosted.count(AUD_HOST_EVENT_SURFACE, 1) == 0);
  for (int i = 0; i < 5; ++i) AUD_CHECK(answered(first + i));
  audio.join();
  std::printf(", longest callback %lld us, silent blocks %d\n",
              graph.longest / 1000, silent);
  AUD_CHECK(graph.late == 0 && silent == 0);
  answerNs = limit;
  longAnswerNs = longLimit;
}

AUD_TEST(a_state_kept_before_is_no_answer_for_one_that_is_lost) {
  const int64_t limit = answerNs;
  answerNs = 20'000'000'000;  // so that macOS gives up first
  {
    Hosted hosted(kTest);
    Graph graph;
    graph.add(hosted);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
    graph.words[0] = {0x2090057F};
    graph.render();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto [code, state] = hosted.ask(
        [](auto* p, int64_t t) { aud_host_plugin_save(p, t); }, 12);
    AUD_CHECK(code == AUD_HOST_ERROR_ENDED && state.length == 0);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_FAILED, 1));
    AudHostBytes last;
    aud_host_plugin_last_state(hosted.plugin, &last);
    AUD_CHECK(last.size > 3 * 1024 * 1024);
    aud_host_free_bytes(&last);
  }
  answerNs = limit;
  std::this_thread::sleep_for(std::chrono::seconds(2));
}

AUD_TEST(a_plugin_that_answers_nothing_can_be_closed) {
  int64_t took = 0;
  Graph graph;
  {
    Hosted hosted(kTest);
    graph.add(hosted);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
    graph.words[0] = {noteOn(5)};
    graph.render();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    aud_host_plugin_save(hosted.plugin, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    took = nowNs();
  }
  took = nowNs() - took;
  AUD_CHECK(took < 100'000'000);
  // The next tests get a plugin that answers.
  std::this_thread::sleep_for(std::chrono::seconds(3));
}

AUD_TEST(a_plugin_that_never_takes_a_new_rate_is_reported) {
  const int64_t longLimit = longAnswerNs;
  longAnswerNs = 500'000'000;
  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  graph.words[0] = {noteOn(5)};
  graph.render();
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  aud_host_plugin_save(hosted.plugin, 1);
  AudPrepareInfo info{};
  info.struct_size = sizeof(info);
  info.sample_rate = 44100;
  info.max_frames = 512;
  type->vtable->prepare(graph.nodes[0], &info);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_FAILED, 1));
  AUD_CHECK(hosted.errorCode() == AUD_HOST_ERROR_HANGS);
  longAnswerNs = longLimit;
  std::this_thread::sleep_for(std::chrono::seconds(3));
}

AUD_TEST(units_of_version_2_come_and_go) {
  // Each load meets the end of the process that held the one before.
  for (int i = 0; i < 4; ++i) {
    Hosted hosted(i % 2 == 0 ? kSampler : kDls);
    Graph graph;
    graph.add(hosted);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  }
}

AUD_TEST(a_helper_that_stays_away_is_a_failure) {
  Loader real = loader;
  __block std::atomic<int>* asked = new std::atomic<int>(0);
  loader = ^(AudioComponentDescription, void (^done)(AUAudioUnit*, NSError*)) {
    asked->fetch_add(1);
    done(nil, [NSError errorWithDomain:NSCocoaErrorDomain
                                  code:NSXPCConnectionInterrupted
                              userInfo:nil]);
  };
  Hosted hosted(kTest);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_FAILED));
  AUD_CHECK(hosted.errorCode() == AUD_HOST_ERROR_LOAD);
  AUD_CHECK(asked->load() == 10);
  loader = real;
}

AUD_TEST(ids_survive_codes_that_do_not_print) {
  AudioComponentDescription d{'aumu', 0x01020304, 'a:bc', 0, 0};
  NSString* id = idOf(d);
  AUD_CHECK([id isEqualToString:@"aumu:0x01020304:0x613a6263"]);
  AudioComponentDescription back;
  AUD_CHECK(descriptionOf(id, &back));
  AUD_CHECK(back.componentSubType == d.componentSubType &&
            back.componentManufacturer == d.componentManufacturer);
  for (NSString* wrong in @[ @"", @"aumu:test", @"aumu:test:AudTx",
                             @"aumu:0xzzzzzzzz:AudT" ]) {
    AUD_CHECK(!descriptionOf(wrong, &back));
  }
}

// The window of the surface, looked up on the main thread.
static NSWindow* surfaceWindow() {
  __block NSWindow* found = nil;
  dispatch_sync(dispatch_get_main_queue(), ^{
    for (NSWindow* window in NSApp.windows) {
      if (window.visible) found = window;
    }
  });
  return found;
}

static NSString* titleOf(NSWindow* window) {
  __block NSString* title = nil;
  dispatch_sync(dispatch_get_main_queue(), ^{ title = [window.title copy]; });
  return title;
}

AUD_TEST(the_surface_opens_and_a_person_closes_it) {
  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  AUD_CHECK(aud_host_plugin_has_surface(hosted.plugin) == 1);
  std::thread user([&] {
    const auto show = [](auto* p, int64_t t) {
      aud_host_plugin_show_surface(p, t, nullptr);
    };
    AUD_CHECK(hosted.ask(show).first == AUD_HOST_OK);
    NSWindow* window = surfaceWindow();
    AUD_CHECK(window != nil);
    // Without a title the name of the plugin stands there.
    NSString* name = titleOf(window);
    AUD_CHECK(name.length > 0);
    AUD_CHECK(hosted.count(AUD_HOST_EVENT_SURFACE, 1) == 1);
    // Asked for again, it is the same window.
    AUD_CHECK(hosted.ask(show).first == AUD_HOST_OK);
    AUD_CHECK(surfaceWindow() == window);
    // Under another title, too, which it takes.
    AUD_CHECK(hosted.ask([](auto* p, int64_t t) {
                       aud_host_plugin_show_surface(p, t, "Pad – Größe");
                     }).first == AUD_HOST_OK);
    AUD_CHECK(surfaceWindow() == window);
    AUD_CHECK([titleOf(window) isEqualToString:@"Pad – Größe"]);
    AUD_CHECK(hosted.ask(show).first == AUD_HOST_OK);
    AUD_CHECK([titleOf(window) isEqualToString:name]);
    usleep(300'000);
    dispatch_sync(dispatch_get_main_queue(), ^{ [window performClose:nil]; });
    AUD_CHECK(eventually(
        [&] { return hosted.count(AUD_HOST_EVENT_SURFACE, 0) == 1; }));
    // And once more, closed by the app this time.
    AUD_CHECK(hosted.ask(show).first == AUD_HOST_OK);
    AUD_CHECK(hosted.ask([](auto* p, int64_t t) {
                       aud_host_plugin_close_surface(p, t);
                     }).first == AUD_HOST_OK);
    AUD_CHECK(eventually(
        [&] { return hosted.count(AUD_HOST_EVENT_SURFACE, 0) == 2; }));
    AUD_CHECK(surfaceWindow() == nil);
  });
  // The sound goes on meanwhile.
  int worst = 0;
  graph.play(2, [&](int block) {
    if (block % 187 == 0) graph.words[0] = {noteOn(60 + block / 187)};
    if (block > 60) worst = std::max(worst, graph.silentBlocks[0]);
  });
  user.join();
  AUD_CHECK(graph.late == 0 && worst == 0);
}

AUD_TEST(the_surface_appears_under_the_title_asked_for_last) {
  Hosted hosted(kTest);
  Graph graph;
  graph.add(hosted);
  AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
  // The second one comes while the plugin still makes its surface.
  aud_host_plugin_show_surface(hosted.plugin, ++hosted.token, "Pad");
  AUD_CHECK(hosted.ask([](auto* p, int64_t t) {
                     aud_host_plugin_show_surface(p, t, "Bass");
                   }).first == AUD_HOST_OK);
  AUD_CHECK(eventually([&] { return surfaceWindow() != nil; }));
  AUD_CHECK([titleOf(surfaceWindow()) isEqualToString:@"Bass"]);
}

AUD_TEST(the_surface_goes_with_its_plugin) {
  {
    Hosted hosted(kTest);
    Graph graph;
    graph.add(hosted);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_READY));
    AUD_CHECK(hosted.ask([](auto* p, int64_t t) {
                       aud_host_plugin_show_surface(p, t, "Bass");
                     }).first == AUD_HOST_OK);
    // It opens under its title.
    AUD_CHECK([titleOf(surfaceWindow()) isEqualToString:@"Bass"]);
  }
  AUD_CHECK(eventually([&] { return surfaceWindow() == nil; }));
}

int main() {
  @autoreleasepool {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    [NSApplication sharedApplication];
    NSApp.activationPolicy = NSApplicationActivationPolicyAccessory;
    std::thread([] {
      @autoreleasepool {
        std::exit(aud_test::run());
      }
    }).detach();
    [NSApp run];
  }
}
