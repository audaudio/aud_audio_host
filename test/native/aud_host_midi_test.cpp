// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_midi.hpp"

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
