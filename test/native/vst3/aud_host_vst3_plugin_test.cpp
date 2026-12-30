// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The host with the plugins of test/vst3, through the C API and the node.

#include <atomic>
#include <thread>

#include "aud_host_vst3_plugin.hpp"
#include "aud_host_vst3_rig.hpp"

using namespace aud_test;
using aud_host::answerNs;
using aud_host::longAnswerNs;

namespace {

int firstSound(const std::vector<float>& sound) {
  return int(std::find_if(sound.begin(), sound.end(),
                          [](float x) { return x != 0; }) -
             sound.begin());
}

// The presses of the button of the surface, which a state of the test unit
// starts with, behind the 48 bytes of its frame.
int pressesIn(const std::string& state) { return state[48]; }

// Another limit for the answers while a test runs.
struct Limits {
  const int64_t answer = answerNs, longAnswer = longAnswerNs;
  Limits(int64_t shorter, int64_t longer) {
    answerNs = shorter;
    longAnswerNs = longer;
  }
  ~Limits() {
    answerNs = answer;
    longAnswerNs = longAnswer;
  }
};

void sleepMs(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

}  // namespace

// ............................................................................
// Sound

AUD_TEST(a_note_sounds_at_its_frame_and_the_latency_of_the_plugin) {
  Played played;
  AUD_CHECK(aud_host_plugin_latency(played.hosted.plugin) == 64);
  played.graph.words[0] = {noteOn(69)};
  // The sine starts at zero, so the first frame that is not is one later.
  AUD_CHECK(firstSound(played.graph.sound(480, 37)) == 37 + 64 + 1);
  AUD_CHECK(played.graph.last[0][300] == played.graph.last[0][kFrames + 300]);
  AUD_CHECK(aud_host_plugin_late_blocks(played.hosted.plugin) == 0);
}

AUD_TEST(a_plugin_with_one_channel_plays_on_both) {
  Played played(kMonoId);
  AUD_CHECK(aud_host_plugin_latency(played.hosted.plugin) == 0);
  AUD_CHECK(aud_host_plugin_has_surface(played.hosted.plugin) == 0);
  played.graph.words[0] = {noteOn(69)};
  // Its tail has no end, so the sound of the latency stays, 64 frames.
  AUD_CHECK(firstSound(played.graph.sound(480)) == 65);
  AUD_CHECK(played.graph.last[0][300] == played.graph.last[0][kFrames + 300]);
  AUD_CHECK(played.hosted.show() == AUD_HOST_ERROR_SURFACE);
}

AUD_TEST(a_controller_moves_the_parameter_the_plugin_names_for_it) {
  Played played;
  played.graph.words[0] = {0x20B00700};  // volume 0
  played.graph.sound(480);
  played.graph.words[0] = {noteOn(69)};
  AUD_CHECK(peakOf(played.graph.sound(4800)) == 0);
  AUD_CHECK(eventually([&] {
    return contains(played.hosted.params(1, 1), "\"position\":0,");
  }));
  played.graph.words[0] = {0x20B0077F};
  AUD_CHECK(peakOf(played.graph.sound(4800)) > 0.05);
}

AUD_TEST(a_plugin_may_name_another_parameter_for_a_controller) {
  Played played;
  played.graph.words[0] = {noteOn(7)};
  played.graph.sound(480);
  AUD_CHECK(eventually([&] {
    played.graph.words[0] = {0x20B0077F};
    played.graph.sound(480);
    return contains(played.hosted.params(8, 1), "\"position\":1,");
  }));
  // The one of before stays where it is.
  AUD_CHECK(played.hosted.set("1", 0.25) == AUD_HOST_OK);
  played.graph.words[0] = {0x20B0077F};
  played.graph.sound(480);
  AUD_CHECK(played.hosted.state().first == AUD_HOST_OK);
  AUD_CHECK(contains(played.hosted.params(1, 1), "\"position\":0.25"));
}

AUD_TEST(a_plugin_may_get_another_latency) {
  Played played;
  Hosted& hosted = played.hosted;
  played.graph.words[0] = {noteOn(6)};
  played.graph.sound(480);
  AUD_CHECK(eventually(
      [&] { return aud_host_plugin_latency(hosted.plugin) == 128; }));
  AUD_CHECK(hosted.state().first == AUD_HOST_OK);
  played.graph.words[0] = {noteOn(69)};
  AUD_CHECK(firstSound(played.graph.sound(480)) == 128 + 1);
  AUD_CHECK(hosted.status() == AUD_HOST_STATUS_READY);
  AUD_CHECK(hosted.count(AUD_HOST_EVENT_PARAM_LIST, 0) == 0);
}

AUD_TEST(a_plugin_follows_the_graph_to_another_rate) {
  Played played;
  played.graph.prepare(0, 96000);
  AUD_CHECK(eventually([&] {
    played.graph.words[0] = {noteOn(69)};
    return peakOf(played.graph.sound(960)) > 0;
  }));
  AUD_CHECK(played.hosted.status() == AUD_HOST_STATUS_READY);
  AUD_CHECK(aud_host_plugin_latency(played.hosted.plugin) == 64);
}

AUD_TEST(a_plugin_that_does_not_take_the_rate_says_so) {
  Played played(kMonoId);
  played.graph.prepare(0, 192000);
  AUD_CHECK(played.hosted.becomes(AUD_HOST_STATUS_FAILED));
  AUD_CHECK(played.hosted.error().first == AUD_HOST_ERROR_FORMAT);
  AUD_CHECK(peakOf(played.graph.sound(480)) == 0);
}

AUD_TEST(a_plugin_that_is_not_installed_says_so) {
  for (const char* id : {"41554454455354310000000000000004", "nothing", ""}) {
    Hosted hosted(id);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_FAILED));
    AUD_CHECK(hosted.error().first == AUD_HOST_ERROR_MISSING);
    AUD_CHECK(hosted.state().first == AUD_HOST_ERROR_MISSING);
  }
}

AUD_TEST(a_plugin_without_a_graph_waits) {
  Hosted hosted(kUnitId);
  sleepMs(300);
  AUD_CHECK(hosted.status() == AUD_HOST_STATUS_LOADING);
  AUD_CHECK(hosted.state().first == AUD_HOST_ERROR_CLOSED);
}

// ............................................................................
// State

AUD_TEST(a_state_goes_out_and_comes_back) {
  Played played;
  const auto [code, before] = played.hosted.state();
  AUD_CHECK(code == AUD_HOST_OK && before.size() > 3 * 1024 * 1024);
  AUD_CHECK(pressesIn(before) == 0);
  // An edit is in the state that is asked for right after it, though it goes to
  // the processor with a render that nobody asks for here.
  AUD_CHECK(played.hosted.set("129", 1) == AUD_HOST_OK);
  const std::string after = played.hosted.state().second;
  AUD_CHECK(pressesIn(after) == 1);
  AUD_CHECK(eventually(
      [&] { return played.hosted.count(AUD_HOST_EVENT_STATE, 0) > 0; }));
  AUD_CHECK(played.hosted.restore(before) == AUD_HOST_OK);
  AUD_CHECK(pressesIn(played.hosted.state().second) == 0);
  AUD_CHECK(played.hosted.lastState() == before);

  Played other(kUnitId, &after);
  AUD_CHECK(pressesIn(other.hosted.state().second) == 1);
}

AUD_TEST(the_state_of_one_object_is_there_once) {
  Played played(kMonoId);
  const std::string state = played.hosted.state().second;
  AUD_CHECK(played.hosted.set("7", 0.25) == AUD_HOST_OK);
  AUD_CHECK(contains(played.hosted.params(0, 1), "\"position\":0.25"));
  AUD_CHECK(played.hosted.restore(state) == AUD_HOST_OK);
  AUD_CHECK(contains(played.hosted.params(0, 1), "\"position\":0.5"));
  // What changed on the way is told like any other change.
  AUD_CHECK(eventually(
      [&] { return played.hosted.count(AUD_HOST_EVENT_PARAMS, 0) == 1; }));
  AUD_CHECK(contains(played.hosted.changes(), "\"id\":\"7\""));
}

AUD_TEST(a_state_that_is_none_is_refused) {
  Played played;
  std::string state = played.hosted.state().second;
  std::string foreign = state;
  foreign[8 + 31] = '3';
  for (const std::string& wrong :
       {std::string(), std::string("abc"), foreign,
        state.substr(0, state.size() - 1)}) {
    AUD_CHECK(played.hosted.restore(wrong) == AUD_HOST_ERROR_STATE);
    Hosted hosted(kUnitId, &wrong);
    played.graph.add(hosted);
    AUD_CHECK(hosted.becomes(AUD_HOST_STATUS_FAILED));
    AUD_CHECK(hosted.error().first == AUD_HOST_ERROR_STATE);
    // What the app handed over is still there.
    AUD_CHECK(hosted.lastState() == wrong);
  }
  AUD_CHECK(played.hosted.restore(state) == AUD_HOST_OK);
}

AUD_TEST(a_state_is_read_again_after_a_change) {
  Played played;
  AUD_CHECK(pressesIn(played.hosted.lastState()) == 0);
  AUD_CHECK(played.hosted.set("129", 1) == AUD_HOST_OK);
  AUD_CHECK(eventually(
      [&] { return pressesIn(played.hosted.lastState()) == 1; }));
}

// ............................................................................
// Parameters

AUD_TEST(the_parameters_come_in_pages) {
  Played played;
  const std::string page = played.hosted.params(1, 4);
  AUD_CHECK(contains(page, "{\"total\":130,\"params\":[{\"id\":\"1\",\"name\":"
                           "\"Group 1 value 2\",\"unit\":\"%\",\"text\":\"50\","
                           "\"position\":0.5,\"steps\":0}"));
  AUD_CHECK(contains(page, "\"id\":\"3\"") && contains(page, "\"steps\":2}"));
  AUD_CHECK(contains(page, "\"id\":\"4\"") && contains(page, "\"steps\":3}"));
  AUD_CHECK(!contains(page, "\"id\":\"5\""));
  AUD_CHECK(played.hosted.params(130, 64) == "{\"total\":130,\"params\":[]}");
  AUD_CHECK(contains(played.hosted.params(-5, 6), "[{\"id\":\"0\""));
  AUD_CHECK(contains(played.hosted.params(129, INT32_MAX), "\"id\":\"129\""));
}

AUD_TEST(a_parameter_takes_a_place) {
  Played played;
  const auto after = [&](const char* id, double position) {
    AUD_CHECK(played.hosted.set(id, position) == AUD_HOST_OK);
    return played.hosted.params(std::atoi(id), 1);
  };
  AUD_CHECK(contains(after("5", 0.25), "\"text\":\"25\",\"position\":0.25"));
  AUD_CHECK(contains(after("5", 7), "\"position\":1,"));
  AUD_CHECK(contains(after("5", NAN), "\"position\":0,"));
  // One of three places.
  AUD_CHECK(contains(after("4", 0.4), "\"position\":0.5"));
  for (const char* id : {"130", "1000", "", "x", "5x", "-1", "4294967301"}) {
    AUD_CHECK(played.hosted.set(id, 0) == AUD_HOST_ERROR_PARAM);
  }
  // Nobody hears of what was asked for, but of what the plugin moves itself.
  AUD_CHECK(eventually([&] {
    return played.hosted.count(AUD_HOST_EVENT_PARAMS, 0) > 0;
  }));
  const std::string changes = played.hosted.changes();
  AUD_CHECK(contains(changes, "\"id\":\"0\""));
  AUD_CHECK(!contains(changes, "\"id\":\"5\""));
  AUD_CHECK(played.hosted.changes() == "{\"params\":[]}" ||
            contains(played.hosted.changes(), "\"params\":["));
}

AUD_TEST(a_parameter_without_words_shows_its_number) {
  Played played(kMonoId);
  AUD_CHECK(contains(played.hosted.params(0, 1), "\"text\":\"50\""));
}

AUD_TEST(every_edit_reaches_the_processor) {
  Played played;
  // Many more than one block takes of a parameter.
  for (int i = 0; i < 100; ++i) {
    aud_host_plugin_set_param(played.hosted.plugin, ++played.hosted.token,
                              "129", 1);
  }
  AUD_CHECK(pressesIn(played.hosted.state().second) == 100);
}

AUD_TEST(a_plugin_may_swap_its_list_of_parameters) {
  Played played;
  Hosted& hosted = played.hosted;
  AUD_CHECK(hosted.count(AUD_HOST_EVENT_PARAM_LIST, 0) == 0);
  for (int round = 1; round <= 2; ++round) {
    played.graph.words[0] = {noteOn(4)};
    played.graph.render();
    AUD_CHECK(eventually(
        [&] { return hosted.count(AUD_HOST_EVENT_PARAM_LIST, 0) == round; }));
    const bool other = round == 1;
    AUD_CHECK(contains(hosted.params(0, 64),
                       other ? "\"total\":3," : "\"total\":130,"));
    AUD_CHECK(hosted.set("50", 0.4) ==
              (other ? AUD_HOST_ERROR_PARAM : AUD_HOST_OK));
    if (!other) continue;
    // The first of the other list moves its second.
    hosted.changes();
    AUD_CHECK(hosted.set("0", 0.4) == AUD_HOST_OK);
    std::string heard;
    AUD_CHECK(eventually([&] {
      heard += hosted.changes();
      return contains(heard, "\"id\":\"1\"");
    }));
    AUD_CHECK(contains(heard, "Other 2") && !contains(heard, "Other 1"));
  }
}

// ............................................................................
// Faults

namespace {

// Three plugins play; `faults` of them get a note that stops them for two
// seconds. The third has to play on.
void hangBeside(int faults) {
  Hosted healthy(kMonoId);
  std::vector<std::unique_ptr<Hosted>> units;
  Graph graph;
  // The ones that fail come first, where they could take the time of others.
  for (int i = 0; i < 2; ++i) {
    units.push_back(std::make_unique<Hosted>(kUnitId));
    graph.add(*units.back());
  }
  graph.add(healthy);
  AUD_CHECK(healthy.becomes(AUD_HOST_STATUS_READY));
  for (auto& unit : units) AUD_CHECK(unit->becomes(AUD_HOST_STATUS_READY));
  int64_t faultAt = 0;
  int worst = 0;
  graph.play(2.5, [&](int block) {
    if (block % 50 == 0) {
      for (auto& words : graph.words) words = {noteOn(48 + block / 50)};
    }
    if (block == 105) {
      faultAt = nowNs();
      for (int i = 0; i < faults; ++i) graph.words[size_t(i)] = {noteOn(2)};
    }
    if (block > 20) worst = std::max(worst, graph.silentBlocks[2]);
  });
  std::printf("  %d at once: longest callback %lld us\n", faults,
              graph.longest / 1000);
  AUD_CHECK(graph.late == 0 && worst == 0);
  AUD_CHECK(healthy.status() == AUD_HOST_STATUS_READY);
  if (faults == 1) AUD_CHECK(units[1]->status() == AUD_HOST_STATUS_READY);
  for (int i = 0; i < faults; ++i) {
    Hosted& unit = *units[size_t(i)];
    AUD_CHECK(unit.becomes(AUD_HOST_STATUS_FAILED, 1));
    AUD_CHECK(unit.error().first == AUD_HOST_ERROR_HANGS);
    std::lock_guard<std::mutex> lock(unit.mutex);
    AUD_CHECK(unit.failedAt - faultAt < 1'000'000'000);
  }
}

}  // namespace

AUD_TEST(a_hang_leaves_the_others_playing) { hangBeside(1); }
AUD_TEST(two_hangs_leave_the_others_playing) { hangBeside(2); }

AUD_TEST(a_plugin_loads_beside_one_that_plays) {
  Played playing;
  std::atomic<bool> done{false};
  std::thread loads([&] {
    for (int i = 0; i < 3; ++i) Played other(i % 2 == 0 ? kMonoId : kUnitId);
    done = true;
  });
  int worst = 0;
  playing.graph.play(1.5, [&](int block) {
    if (block % 50 == 0) playing.graph.words[0] = {noteOn(60)};
    if (block > 20) worst = std::max(worst, playing.graph.silentBlocks[0]);
  });
  loads.join();
  AUD_CHECK(done && playing.graph.late == 0 && worst == 0);
}

AUD_TEST(a_plugin_that_hangs_while_the_rate_changes_is_reported) {
  Played played;
  played.graph.words[0] = {noteOn(2)};
  played.graph.render();
  played.graph.prepare(0, 44100);
  AUD_CHECK(played.hosted.becomes(AUD_HOST_STATUS_FAILED, 1.5));
  AUD_CHECK(played.hosted.error().first == AUD_HOST_ERROR_HANGS);
}

AUD_TEST(a_plugin_that_answers_nothing_holds_up_no_sound) {
  Limits limits(500'000'000, 1'000'000'000);
  Played played;
  Hosted& hosted = played.hosted;
  const size_t stateSize = hosted.state().second.size();
  // Plays while the plugin answers nothing for three seconds.
  std::atomic<bool> hangs{false};
  int silent = 0;
  std::thread audio([&] {
    Graph& graph = played.graph;
    graph.play(4.5, [&](int block) {
      if (block % 50 == 0) graph.words[0] = {noteOn(60 + block / 50)};
      if (block == 27) graph.words[0] = {noteOn(5)};
      if (block == 45) hangs = true;
      if (block > 20) silent = std::max(silent, graph.silentBlocks[0]);
    });
  });
  AUD_CHECK(eventually([&] { return hangs.load(); }));
  const int64_t first = hosted.token + 1;
  hosted.token += 5;
  const uint8_t none = 0;
  aud_host_plugin_save(hosted.plugin, first);
  aud_host_plugin_params(hosted.plugin, first + 1, 0, 64);
  aud_host_plugin_set_param(hosted.plugin, first + 2, "5", 0.75);
  aud_host_plugin_show_surface(hosted.plugin, first + 3, nullptr);
  aud_host_plugin_restore(hosted.plugin, first + 4, &none, 1);
  const auto answered = [&](int64_t token) {
    return hosted.count(AUD_HOST_EVENT_ANSWER, token) == 1;
  };
  AUD_CHECK(eventually(
      [&] {
        return answered(first) && answered(first + 1) && answered(first + 2);
      },
      0.9));
  AUD_CHECK(eventually(
      [&] { return answered(first + 3) && answered(first + 4); }, 0.7));
  for (int i = 0; i < 5; ++i) {
    AUD_CHECK(hosted.answer(first + i) ==
              std::make_pair(int32_t(AUD_HOST_ERROR_HANGS), std::string()));
  }
  // It still plays, so it is still ready, and its last state is there.
  AUD_CHECK(hosted.status() == AUD_HOST_STATUS_READY);
  AUD_CHECK(hosted.lastState().size() == stateSize);
  // Once it is back it answers again, and what was given up is not done.
  sleepMs(2300);
  AUD_CHECK(contains(hosted.params(5, 1), "\"position\":0,"));
  AUD_CHECK(hosted.state().first == AUD_HOST_OK);
  AUD_CHECK(hosted.count(AUD_HOST_EVENT_SURFACE, 1) == 0);
  for (int i = 0; i < 5; ++i) AUD_CHECK(answered(first + i));
  audio.join();
  std::printf("  longest callback %lld us, silent blocks %d\n",
              played.graph.longest / 1000, silent);
  AUD_CHECK(played.graph.late == 0 && silent == 0);
}

AUD_TEST(a_plugin_that_answers_nothing_can_be_closed) {
  auto played = std::make_unique<Played>();
  played->graph.words[0] = {noteOn(5)};
  played->graph.render();
  sleepMs(200);
  aud_host_plugin_save(played->hosted.plugin, 1);
  const int64_t start = nowNs();
  played = nullptr;
  AUD_CHECK(nowNs() - start < 100'000'000);
  // The next one waits until the thread of the plugins is free.
  Played next;
  AUD_CHECK(nowNs() - start > 1'000'000'000);
}

AUD_TEST(a_plugin_that_never_takes_a_new_rate_is_reported) {
  Limits limits(answerNs, 500'000'000);
  Played played;
  played.graph.words[0] = {noteOn(5)};
  played.graph.render();
  sleepMs(200);
  played.graph.prepare(0, 44100);
  AUD_CHECK(played.hosted.becomes(AUD_HOST_STATUS_FAILED, 1));
  AUD_CHECK(played.hosted.error().first == AUD_HOST_ERROR_HANGS);
}

AUD_TEST(plugins_come_and_go) {
  for (int i = 0; i < 12; ++i) {
    Played played(i % 3 == 0 ? kMonoId : kUnitId);
    played.graph.words[0] = {noteOn(60)};
    played.graph.render();
  }
  // Closed right after a change, whose news are on their way.
  for (int i = 0; i < 25; ++i) {
    Played played(i % 2 == 0 ? kMonoId : kUnitId);
    aud_host_plugin_set_param(played.hosted.plugin, 1, "7", 0.5);
    played.graph.words[0] = {0x20B00700};
    played.graph.render();
    sleepMs(i * 3);
  }
  // Closed at any point of a load.
  Graph graph;
  for (int ms : {0, 0, 1, 2, 3, 5, 8, 13, 21, 34}) {
    Hosted hosted(kUnitId);
    graph.add(hosted);
    sleepMs(ms);
  }
}
