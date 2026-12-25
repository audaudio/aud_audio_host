// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The way of the events into a plugin: UMP packets become MIDI 1.0 messages,
// which every plugin understands, and what comes while a plugin is not
// listening - it hangs, or it is late - is kept as far as it still matters
// afterwards: the note offs and the last value of every controller. Header
// only; nothing allocates.

#ifndef AUD_HOST_MIDI_HPP
#define AUD_HOST_MIDI_HPP

#include <array>
#include <bitset>
#include <cstdint>

#include "aud_abi.h"
#include "aud_ump.h"

namespace aud_host {

// A MIDI 1.0 message at a frame of a block.
struct Midi {
  uint32_t offset = 0;
  uint8_t length = 0;
  uint8_t bytes[3] = {0, 0, 0};
};

// The messages of one block.
class MidiBlock {
 public:
  static constexpr uint32_t kCapacity = 1024;

  void clear() { count_ = 0; }
  uint32_t count() const { return count_; }
  const Midi& operator[](uint32_t i) const { return items_[i]; }
  const Midi* data() const { return items_.data(); }

  // Appends a message; false when the block is full.
  bool add(uint32_t offset, uint8_t status, uint32_t a, uint32_t b = 0) {
    if (count_ == kCapacity) return false;
    const uint8_t kind = status & 0xF0;
    Midi& midi = items_[count_++];
    midi.offset = offset;
    midi.length = kind == 0xC0 || kind == 0xD0 ? 2 : 3;
    midi.bytes[0] = status;
    midi.bytes[1] = static_cast<uint8_t>(a & 0x7F);
    midi.bytes[2] = static_cast<uint8_t>(b & 0x7F);
    return true;
  }

 private:
  std::array<Midi, kCapacity> items_;
  uint32_t count_ = 0;
};

// Turns a channel voice packet into MIDI 1.0 messages, at most four of them
// for a registered controller. The per-note controllers and pitch bends of
// MIDI 2.0 have no counterpart and are left out, as is everything that is no
// channel voice message. False when the block had no room.
inline bool toMidi1(const uint32_t* words, uint32_t offset, MidiBlock& out) {
  const uint32_t w0 = words[0];
  const uint32_t w1 = words[1];
  if (!aud_ump_is_channel_voice(w0)) return true;
  const uint32_t status = aud_ump_status(w0);
  const uint8_t channel = static_cast<uint8_t>(aud_ump_channel(w0));
  const uint8_t byte = static_cast<uint8_t>(status << 4 | channel);
  if (aud_ump_message_type(w0) == AUD_UMP_TYPE_MIDI1_CHANNEL_VOICE) {
    return out.add(offset, byte, w0 >> 8, w0);
  }
  const uint8_t control = static_cast<uint8_t>(0xB0 | channel);
  switch (status) {
    case AUD_UMP_STATUS_NOTE_ON: {
      // A velocity of zero is a note on in MIDI 2.0 and a note off in 1.0.
      const uint32_t velocity = w1 >> 25;
      return out.add(offset, byte, w0 >> 8, velocity == 0 ? 1 : velocity);
    }
    case AUD_UMP_STATUS_NOTE_OFF:
      return out.add(offset, byte, w0 >> 8, w1 >> 25);
    case AUD_UMP_STATUS_POLY_PRESSURE:
    case AUD_UMP_STATUS_CONTROL_CHANGE:
      return out.add(offset, byte, w0 >> 8, w1 >> 25);
    case AUD_UMP_STATUS_CHANNEL_PRESSURE:
      return out.add(offset, byte, w1 >> 25);
    case AUD_UMP_STATUS_PITCH_BEND:
      return out.add(offset, byte, w1 >> 18, w1 >> 25);
    case AUD_UMP_STATUS_PROGRAM_CHANGE: {
      bool ok = true;
      if ((w0 & 1) != 0) {  // the bank is valid
        ok = out.add(offset, control, 0, w1 >> 8) &&
             out.add(offset, control, 32, w1);
      }
      return out.add(offset, byte, w1 >> 24) && ok;
    }
    case AUD_UMP_STATUS_REGISTERED_CONTROLLER:
    case AUD_UMP_STATUS_ASSIGNABLE_CONTROLLER: {
      const bool registered = status == AUD_UMP_STATUS_REGISTERED_CONTROLLER;
      return out.add(offset, control, registered ? 101 : 99, w0 >> 8) &&
             out.add(offset, control, registered ? 100 : 98, w0) &&
             out.add(offset, control, 6, w1 >> 25) &&
             out.add(offset, control, 38, w1 >> 18);
    }
    default:
      return true;
  }
}

// What a plugin sounds, and what it has to hear once it listens again.
class MidiLedger {
 public:
  // The plugin gets `midi`.
  void deliver(const Midi& midi) {
    const Kind kind = kindOf(midi);
    if (kind == Kind::noteOn) sounding_.set(noteIndex(midi));
    if (kind == Kind::noteOff) sounding_.reset(noteIndex(midi));
  }

  // The plugin does not get `midi`. A note that begins now is lost: played
  // later it would be wrong.
  void miss(const Midi& midi) {
    const uint32_t channel = midi.bytes[0] & 0xF;
    switch (kindOf(midi)) {
      case Kind::noteOff:
        if (sounding_.test(noteIndex(midi))) ended_.set(noteIndex(midi));
        break;
      case Kind::control:
        controls_[channel][midi.bytes[1]] = midi.bytes[2];
        changed_.set(channel * 128 + midi.bytes[1]);
        break;
      case Kind::pressure:
        pressure_[channel] = midi.bytes[1];
        pressed_.set(channel);
        break;
      case Kind::bend:
        bend_[channel] = {midi.bytes[1], midi.bytes[2]};
        bent_.set(channel);
        break;
      default:
        return;
    }
    waiting_ = true;
  }

  // Appends what was missed, at the first frame of the block. What has no
  // room waits for the next one.
  void catchUp(MidiBlock& out) {
    if (!waiting_) return;
    bool room = true;
    for (uint32_t i = 0; room && i < ended_.size(); ++i) {
      if (!ended_.test(i)) continue;
      room = out.add(0, static_cast<uint8_t>(0x80 | i / 128), i % 128);
      if (!room) break;
      ended_.reset(i);
      sounding_.reset(i);
    }
    for (uint32_t i = 0; room && i < changed_.size(); ++i) {
      if (!changed_.test(i)) continue;
      room = out.add(0, static_cast<uint8_t>(0xB0 | i / 128), i % 128,
                     controls_[i / 128][i % 128]);
      if (room) changed_.reset(i);
    }
    for (uint32_t c = 0; room && c < 16; ++c) {
      if (pressed_.test(c)) {
        room = out.add(0, static_cast<uint8_t>(0xD0 | c), pressure_[c]);
        if (room) pressed_.reset(c);
      }
      if (room && bent_.test(c)) {
        room = out.add(0, static_cast<uint8_t>(0xE0 | c), bend_[c][0],
                       bend_[c][1]);
        if (room) bent_.reset(c);
      }
    }
    waiting_ = !room;
  }

  // Appends a note off for every note that sounds and forgets what waits.
  void silence(MidiBlock& out) {
    for (uint32_t i = 0; i < sounding_.size(); ++i) {
      if (sounding_.test(i)) {
        out.add(0, static_cast<uint8_t>(0x80 | i / 128), i % 128);
      }
    }
    *this = MidiLedger();
  }

  bool sounds(uint32_t channel, uint32_t note) const {
    return sounding_.test(channel * 128 + note);
  }

 private:
  enum class Kind { noteOn, noteOff, control, pressure, bend, other };

  static Kind kindOf(const Midi& midi) {
    switch (midi.bytes[0] & 0xF0) {
      case 0x80:
        return Kind::noteOff;
      case 0x90:
        return midi.bytes[2] == 0 ? Kind::noteOff : Kind::noteOn;
      case 0xB0:
        return Kind::control;
      case 0xD0:
        return Kind::pressure;
      case 0xE0:
        return Kind::bend;
      default:
        return Kind::other;
    }
  }
  static uint32_t noteIndex(const Midi& midi) {
    return (midi.bytes[0] & 0xFu) * 128 + midi.bytes[1];
  }

  std::bitset<2048> sounding_;
  std::bitset<2048> ended_;
  std::bitset<2048> changed_;
  std::bitset<16> pressed_;
  std::bitset<16> bent_;
  std::array<std::array<uint8_t, 128>, 16> controls_{};
  std::array<uint8_t, 16> pressure_{};
  std::array<std::array<uint8_t, 2>, 16> bend_{};
  bool waiting_ = false;
};

}  // namespace aud_host

#endif  // AUD_HOST_MIDI_HPP
