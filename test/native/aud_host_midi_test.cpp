// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_midi.hpp"

#include <array>
#include <vector>

#include "aud_test.hpp"

using namespace aud_host;

namespace {

using Bytes = std::vector<std::vector<int>>;

Bytes bytesOf(const MidiBlock& block) {
  Bytes all;
  for (uint32_t i = 0; i < block.count(); ++i) {
    all.emplace_back(block[i].bytes, block[i].bytes + block[i].length);
  }
  return all;
}

Bytes convert(uint32_t w0, uint32_t w1 = 0) {
  MidiBlock block;
  const uint32_t words[4] = {w0, w1, 0, 0};
  AUD_CHECK(toMidi1(words, 7, block));
  for (uint32_t i = 0; i < block.count(); ++i) AUD_CHECK(block[i].offset == 7);
  return bytesOf(block);
}

Midi midi(int status, int a, int b = 0) {
  MidiBlock block;
  block.add(0, uint8_t(status), uint32_t(a), uint32_t(b));
  return block[0];
}

}  // namespace

AUD_TEST(midi1_packets_pass_unchanged) {
  AUD_CHECK(convert(0x20903C64) == (Bytes{{0x90, 0x3C, 0x64}}));
  AUD_CHECK(convert(0x20C50A00) == (Bytes{{0xC5, 0x0A}}));
  AUD_CHECK(convert(0x20E17F01) == (Bytes{{0xE1, 0x7F, 0x01}}));
}

AUD_TEST(midi2_packets_become_midi1) {
  // Note on with full velocity; one with velocity zero stays a note on.
  AUD_CHECK(convert(0x40903C00, 0xFFFF0000) == (Bytes{{0x90, 0x3C, 127}}));
  AUD_CHECK(convert(0x40903C00, 0x00000000) == (Bytes{{0x90, 0x3C, 1}}));
  AUD_CHECK(convert(0x40823C00, 0x80000000) == (Bytes{{0x82, 0x3C, 64}}));
  AUD_CHECK(convert(0x40A03C00, 0x80000000) == (Bytes{{0xA0, 0x3C, 64}}));
  AUD_CHECK(convert(0x40B04000, 0xFFFFFFFF) == (Bytes{{0xB0, 64, 127}}));
  AUD_CHECK(convert(0x40D30000, 0x80000000) == (Bytes{{0xD3, 64}}));
  // The middle and the top of the bend.
  AUD_CHECK(convert(0x40E00000, 0x80000000) == (Bytes{{0xE0, 0, 64}}));
  AUD_CHECK(convert(0x40E00000, 0xFFFFFFFF) == (Bytes{{0xE0, 127, 127}}));
}

AUD_TEST(a_program_change_brings_its_bank) {
  AUD_CHECK(convert(0x40C00000, 0x05000000) == (Bytes{{0xC0, 5}}));
  AUD_CHECK(convert(0x40C00001, 0x05000203) ==
            (Bytes{{0xB0, 0, 2}, {0xB0, 32, 3}, {0xC0, 5}}));
}

AUD_TEST(registered_controllers_become_four_messages) {
  AUD_CHECK(convert(0x40200006, 0x80000000) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 6}, {0xB0, 6, 64},
                   {0xB0, 38, 0}}));
  AUD_CHECK(convert(0x40300102, 0xFFFFFFFF) ==
            (Bytes{{0xB0, 99, 1}, {0xB0, 98, 2}, {0xB0, 6, 127},
                   {0xB0, 38, 127}}));
}

AUD_TEST(what_midi1_lacks_is_left_out) {
  AUD_CHECK(convert(0x40603C00, 0x80000000).empty());  // per-note bend
  AUD_CHECK(convert(0x10F80000).empty());              // clock
}

AUD_TEST(a_full_block_says_so) {
  MidiBlock block;
  for (uint32_t i = 0; i < MidiBlock::kCapacity; ++i) {
    AUD_CHECK(block.add(0, 0x90, 60, 1));
  }
  const uint32_t note[4] = {0x20903C64, 0, 0, 0};
  AUD_CHECK(!toMidi1(note, 0, block));
  AUD_CHECK(block.count() == MidiBlock::kCapacity);
}

AUD_TEST(a_missed_note_off_is_made_up_for) {
  MidiLedger ledger;
  ledger.deliver(midi(0x91, 60, 100));
  AUD_CHECK(ledger.sounds(1, 60));
  ledger.miss(midi(0x81, 60));
  ledger.miss(midi(0x81, 61));       // never sounded
  ledger.miss(midi(0x91, 62, 100));  // begins while nobody listens: lost
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(bytesOf(block) == (Bytes{{0x81, 60, 0}}));
  AUD_CHECK(!ledger.sounds(1, 60));
  block.clear();
  ledger.catchUp(block);
  AUD_CHECK(block.count() == 0);
}

AUD_TEST(a_note_on_without_velocity_ends_a_note) {
  MidiLedger ledger;
  ledger.deliver(midi(0x90, 60, 100));
  ledger.deliver(midi(0x90, 60, 0));
  AUD_CHECK(!ledger.sounds(0, 60));
}

AUD_TEST(the_last_value_of_a_controller_is_made_up_for) {
  MidiLedger ledger;
  ledger.miss(midi(0xB0, 64, 127));
  ledger.miss(midi(0xB0, 64, 0));
  ledger.miss(midi(0xD2, 9));
  ledger.miss(midi(0xE3, 1, 2));
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(bytesOf(block) ==
            (Bytes{{0xB0, 64, 0}, {0xD2, 9}, {0xE3, 1, 2}}));
}

AUD_TEST(what_has_no_room_waits_for_the_next_block) {
  MidiLedger ledger;
  ledger.deliver(midi(0x90, 60, 100));
  ledger.miss(midi(0x80, 60));
  ledger.miss(midi(0xB0, 1, 5));
  ledger.miss(midi(0xD0, 9));
  ledger.miss(midi(0xE0, 1, 2));
  MidiBlock full;
  while (full.add(0, 0x90, 1, 1)) {
  }
  ledger.catchUp(full);
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(block.count() == 4);
}

AUD_TEST(silence_ends_every_note) {
  MidiLedger ledger;
  ledger.deliver(midi(0x90, 60, 100));
  ledger.deliver(midi(0x95, 72, 100));
  MidiBlock block;
  ledger.silence(block);
  AUD_CHECK(bytesOf(block) == (Bytes{{0x80, 60, 0}, {0x85, 72, 0}}));
  AUD_CHECK(!ledger.sounds(5, 72));
}

namespace {

// What a plugin hears after it missed `packets`, UMP of two words each.
Bytes heardAfter(const std::vector<std::array<uint32_t, 2>>& packets,
                 MidiLedger ledger = MidiLedger()) {
  for (const auto& packet : packets) {
    MidiBlock missed;
    const uint32_t words[4] = {packet[0], packet[1], 0, 0};
    AUD_CHECK(toMidi1(words, 0, missed));
    for (uint32_t i = 0; i < missed.count(); ++i) ledger.miss(missed[i]);
  }
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(!ledger.waiting());
  return bytesOf(block);
}

}  // namespace

AUD_TEST(a_missed_registered_controller_comes_after_its_selection) {
  // The range of the bend, 48 semitones.
  AUD_CHECK(heardAfter({{0x40200000, 48u << 25}}) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 0}, {0xB0, 6, 48},
                   {0xB0, 38, 0}}));
}

AUD_TEST(several_missed_registered_controllers_survive) {
  // MPE: 15 member channels (RPN 6), the range of the bend (RPN 0) twice, and
  // an assignable controller; the last value of each, in their order.
  AUD_CHECK(heardAfter({{0x40200000, 2u << 25},
                        {0x40200006, 15u << 25},
                        {0x40300102, 9u << 25},
                        {0x40200000, 48u << 25}}) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 6}, {0xB0, 6, 15},
                   {0xB0, 38, 0},
                   {0xB0, 99, 1}, {0xB0, 98, 2}, {0xB0, 6, 9}, {0xB0, 38, 0},
                   {0xB0, 101, 0}, {0xB0, 100, 0}, {0xB0, 6, 48},
                   {0xB0, 38, 0}}));
}

AUD_TEST(the_plugin_ends_with_the_selection_of_the_sender) {
  // The selection reached the plugin, the value did not; then another one.
  MidiLedger ledger;
  ledger.deliver(midi(0xB0, 101, 0));
  ledger.deliver(midi(0xB0, 100, 0));
  ledger.miss(midi(0xB0, 38, 1));
  ledger.miss(midi(0xB0, 6, 12));
  ledger.miss(midi(0xB0, 101, 127));
  ledger.miss(midi(0xB0, 100, 127));
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(bytesOf(block) ==
            (Bytes{{0xB0, 38, 1}, {0xB0, 6, 12}, {0xB0, 101, 127},
                   {0xB0, 100, 127}}));
  // A value for nothing goes to nothing, although a controller was set before.
  AUD_CHECK(heardAfter({{0x40200000, 48u << 25},
                        {0x20B0657F, 0},
                        {0x20B0647F, 0},
                        {0x20B00605, 0}}) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 0}, {0xB0, 6, 48},
                   {0xB0, 38, 0}, {0xB0, 101, 127}, {0xB0, 100, 127},
                   {0xB0, 6, 5}}));
}

AUD_TEST(missed_steps_of_a_registered_controller_add_up) {
  AUD_CHECK(heardAfter({{0x20B06500, 0},
                        {0x20B06402, 0},
                        {0x20B06000, 0},
                        {0x20B06000, 0},
                        {0x20B06100, 0}}) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 2}, {0xB0, 96, 0}}));
  AUD_CHECK(heardAfter({{0x20B06500, 0}, {0x20B06402, 0}, {0x20B06100, 0}}) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 2}, {0xB0, 97, 0}}));
  MidiLedger ledger;
  ledger.miss(midi(0xB0, 101, 0));
  ledger.miss(midi(0xB0, 100, 2));
  for (int i = 0; i < 200; ++i) ledger.miss(midi(0xB0, 96, 0));
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(block.count() == 2 + 127);
}

AUD_TEST(of_too_many_registered_controllers_the_first_is_forgotten) {
  MidiLedger ledger;
  for (uint32_t i = 0; i <= MidiLedger::kSelected; ++i) {
    ledger.miss(midi(0xB0, 99, 1));
    ledger.miss(midi(0xB0, 98, int(i)));
    ledger.miss(midi(0xB0, 6, int(i)));
  }
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(block.count() == MidiLedger::kSelected * 3);
  AUD_CHECK(block[1].bytes[2] == 1 && block[2].bytes[2] == 1);
}

AUD_TEST(a_missed_program_comes_after_its_bank) {
  AUD_CHECK(heardAfter({{0x40C00001, 0x05000102}}) ==
            (Bytes{{0xB0, 0, 1}, {0xB0, 32, 2}, {0xC0, 5}}));
  AUD_CHECK(heardAfter({{0x20C30700, 0}}) == (Bytes{{0xC3, 7}}));
  // A bank after the program is the one of the next program.
  AUD_CHECK(heardAfter({{0x40C00001, 0x05000102}, {0x20B00009, 0}}) ==
            (Bytes{{0xB0, 0, 1}, {0xB0, 32, 2}, {0xC0, 5}, {0xB0, 0, 9}}));
  // The bank reached the plugin; the program after another bank did not.
  MidiLedger ledger;
  ledger.deliver(midi(0xB0, 0, 3));
  AUD_CHECK(heardAfter({{0x20B02004, 0}, {0x20C00600, 0}}, ledger) ==
            (Bytes{{0xB0, 0, 3}, {0xB0, 32, 4}, {0xC0, 6}}));
}

AUD_TEST(a_missed_reset_takes_back_nothing_that_came_after_it) {
  AUD_CHECK(heardAfter({{0x20B00B40, 0},      // expression
                        {0x20E00000, 0},      // the bend at the bottom
                        {0x20B07900, 0},      // reset all controllers
                        {0x20B00B64, 0},      // expression again
                        {0x20B00140, 0}}) ==  // modulation
            (Bytes{{0xE0, 0, 0}, {0xB0, 121, 0}, {0xB0, 11, 100},
                   {0xB0, 1, 64}}));
  // It selects no controller, so a value after it is for nothing; said once
  // more for a plugin that leaves the selection alone.
  AUD_CHECK(heardAfter({{0x40200000, 48u << 25},
                        {0x20B07900, 0},
                        {0x20B00605, 0}}) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 0}, {0xB0, 6, 48},
                   {0xB0, 38, 0}, {0xB0, 121, 0}, {0xB0, 101, 127},
                   {0xB0, 100, 127}, {0xB0, 6, 5}}));
  // The modes keep their order too: poly after mono.
  AUD_CHECK(heardAfter({{0x20B07F00, 0}, {0x20B07E01, 0}, {0x20B07F00, 0}}) ==
            (Bytes{{0xB0, 126, 1}, {0xB0, 127, 0}}));
}

AUD_TEST(silence_keeps_what_was_missed) {
  MidiLedger ledger;
  ledger.deliver(midi(0x90, 60, 100));
  ledger.miss(midi(0x80, 60));
  ledger.miss(midi(0xB0, 7, 90));
  MidiBlock block;
  ledger.silence(block);
  ledger.catchUp(block);
  AUD_CHECK(bytesOf(block) == (Bytes{{0x80, 60, 0}, {0xB0, 7, 90}}));
}

AUD_TEST(what_waits_for_room_comes_whole) {
  MidiLedger ledger;
  ledger.miss(midi(0xB0, 101, 0));
  ledger.miss(midi(0xB0, 100, 0));
  ledger.miss(midi(0xB0, 6, 48));
  MidiBlock nearlyFull;
  while (nearlyFull.room() > 3) nearlyFull.add(0, 0x90, 1, 1);
  ledger.catchUp(nearlyFull);
  AUD_CHECK(nearlyFull.room() == 3 && ledger.waiting());
  MidiBlock block;
  ledger.catchUp(block);
  AUD_CHECK(bytesOf(block) ==
            (Bytes{{0xB0, 101, 0}, {0xB0, 100, 0}, {0xB0, 6, 48}}));
}
