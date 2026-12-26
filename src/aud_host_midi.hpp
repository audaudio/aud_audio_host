// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The way of the events into a plugin: UMP packets become MIDI 1.0 messages,
// which every plugin understands, and what comes while a plugin is not
// listening - it hangs, or it is late - is kept as far as it still matters
// afterwards: the note offs, the last value of every controller, the program.
// Header only; nothing allocates.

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
  uint32_t room() const { return kCapacity - count_; }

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
//
// What was missed is kept once per controller, with its last value, and in the
// order in which the last values came: a reset of all controllers takes back
// what came before it and nothing that came after it. Two kinds are kept as a
// whole, because their messages mean nothing alone: a registered or assignable
// controller is its selection and its value, a program is its bank and its
// number.
class MidiLedger {
 public:
  // The registered and assignable controllers that a channel keeps; of more
  // the one that was missed first is forgotten.
  static constexpr uint32_t kSelected = 32;

  // The plugin gets `midi`.
  void deliver(const Midi& midi) {
    const Kind kind = kindOf(midi);
    if (kind == Kind::noteOn) sounding_.set(noteIndex(midi));
    if (kind == Kind::noteOff) sounding_.reset(noteIndex(midi));
    if (kind != Kind::control) return;
    Channel& channel = channels_[midi.bytes[0] & 0xF];
    channel.follow(midi.bytes[1], midi.bytes[2]);
    channel.told = channel.selection();
  }

  // The plugin does not get `midi`. A note that begins now is lost: played
  // later it would be wrong.
  void miss(const Midi& midi) {
    Channel& channel = channels_[midi.bytes[0] & 0xF];
    const uint8_t a = midi.bytes[1];
    const uint8_t b = midi.bytes[2];
    switch (kindOf(midi)) {
      case Kind::noteOff:
        if (sounding_.test(noteIndex(midi))) ended_.set(noteIndex(midi));
        break;
      case Kind::control:
        channel.follow(a, b);
        channel.missControl(a, b);
        break;
      case Kind::program:
        channel.missProgram(a);
        break;
      case Kind::pressure:
        channel.pressure = a;
        channel.waiting.moveToEnd(kPressure);
        break;
      case Kind::bend:
        channel.bend = {a, b};
        channel.waiting.moveToEnd(kBend);
        break;
      default:
        return;
    }
    waiting_ = true;
  }

  // Appends what was missed, at the first frame of the block. What has no
  // room waits for the next one; until it is through, waiting() tells that
  // whatever comes now has to queue up behind it.
  void catchUp(MidiBlock& out) {
    if (!waiting_) return;
    for (uint32_t i = 0; i < ended_.size(); ++i) {
      if (!ended_.test(i)) continue;
      if (!out.add(0, static_cast<uint8_t>(0x80 | i / 128), i % 128)) return;
      ended_.reset(i);
      sounding_.reset(i);
    }
    for (uint8_t c = 0; c < channels_.size(); ++c) {
      if (!channels_[c].catchUp(c, out)) return;
    }
    waiting_ = false;
  }

  bool waiting() const { return waiting_; }

  // Appends a note off for every note that sounds. What else was missed is
  // still to be heard.
  void silence(MidiBlock& out) {
    for (uint32_t i = 0; i < sounding_.size(); ++i) {
      if (sounding_.test(i)) {
        out.add(0, static_cast<uint8_t>(0x80 | i / 128), i % 128);
      }
    }
    sounding_.reset();
    ended_.reset();
  }

  bool sounds(uint32_t channel, uint32_t note) const {
    return sounding_.test(channel * 128 + note);
  }

 private:
  enum class Kind { noteOn, noteOff, control, program, pressure, bend, other };

  // What a channel may wait to tell: a controller by its number, and these.
  static constexpr uint8_t kProgram = 128;
  static constexpr uint8_t kPressure = 129;
  static constexpr uint8_t kBend = 130;
  static constexpr uint8_t kFirstSelected = 131;
  static constexpr uint8_t kEnd = kFirstSelected + kSelected;

  // The items that wait, the one whose last value is oldest first: a list
  // linked through an array, so that nothing allocates or moves.
  class Queue {
   public:
    Queue() {
      for (uint32_t i = 0; i <= kEnd; ++i) {
        next_[i] = prev_[i] = static_cast<uint8_t>(i);
      }
    }
    bool empty() const { return next_[kEnd] == kEnd; }
    uint8_t first() const { return next_[kEnd]; }
    uint8_t after(uint8_t item) const { return next_[item]; }
    bool has(uint8_t item) const { return next_[item] != item; }
    void remove(uint8_t item) {
      next_[prev_[item]] = next_[item];
      prev_[next_[item]] = prev_[item];
      next_[item] = prev_[item] = item;
    }
    void moveToEnd(uint8_t item) {
      remove(item);
      prev_[item] = prev_[kEnd];
      next_[item] = kEnd;
      next_[prev_[item]] = item;
      prev_[kEnd] = item;
    }

   private:
    // An item that points to itself does not wait.
    std::array<uint8_t, kEnd + 1> next_;
    std::array<uint8_t, kEnd + 1> prev_;
  };

  // The controller that a data entry goes to; 127 in both halves is none.
  struct Selection {
    bool registered = true;
    uint8_t high = 127;
    uint8_t low = 127;
    bool none() const { return high == 127 && low == 127; }
    bool operator==(const Selection& other) const {
      if (none() || other.none()) return none() == other.none();
      return registered == other.registered && high == other.high &&
             low == other.low;
    }
  };

  // The missed value of a selected controller.
  struct Entry {
    static constexpr uint8_t kNothing = 0xFF;
    Selection selection;
    uint8_t high = kNothing;
    uint8_t low = kNothing;
    bool lowFirst = false;  // the halves came in this order
    int8_t steps = 0;       // increments and decrements after the value
  };

  struct Channel {
    Queue waiting;
    std::array<uint8_t, 128> controls{};
    std::array<Entry, kSelected> entries{};
    std::array<uint8_t, 2> bend{};
    uint8_t pressure = 0;
    uint8_t program = 0;
    // The bank of the program that waits, and the one a program would take.
    std::array<uint8_t, 2> programBank{kUnknown, kUnknown};
    std::array<uint8_t, 2> bank{kUnknown, kUnknown};
    // What the sender has selected: the halves for either kind, and the kind.
    Selection registered{true};
    Selection assignable{false};
    bool isRegistered = true;
    // What the plugin has selected.
    Selection told;

    static constexpr uint8_t kUnknown = 0xFF;

    const Selection& selection() const {
      return isRegistered ? registered : assignable;
    }

    // Keeps up with what the sender selects.
    void follow(uint8_t number, uint8_t value) {
      if (number == 0 || number == 32) bank[number / 32] = value;
      if (number >= 98 && number <= 101) {
        isRegistered = number >= 100;
        Selection& half = isRegistered ? registered : assignable;
        (number % 2 == 0 ? half.low : half.high) = value;
      }
      // A reset of all controllers selects none.
      if (number == 121) {
        registered = {true};
        assignable = {false};
      }
    }

    void missControl(uint8_t number, uint8_t value) {
      if (number >= 98 && number <= 101) return;  // selection() has it
      const bool data = isData(number);
      if (data && !selection().none()) return missSelected(number, value);
      controls[number] = value;
      waiting.moveToEnd(number);
    }

    static bool isData(uint8_t number) {
      return number == 6 || number == 38 || number == 96 || number == 97;
    }

    void missSelected(uint8_t number, uint8_t value) {
      const uint8_t item = itemOf(selection());
      Entry& entry = entries[item - kFirstSelected];
      if (number == 6) {
        // A new value: what stepped the old one is over.
        entry.lowFirst = entry.low != Entry::kNothing;
        entry.high = value;
        entry.steps = 0;
      } else if (number == 38) {
        entry.lowFirst = false;
        entry.low = value;
      } else {
        const int steps = entry.steps + (number == 96 ? 1 : -1);
        entry.steps = static_cast<int8_t>(steps < -127  ? -127
                                          : steps > 127 ? 127
                                                        : steps);
      }
      waiting.moveToEnd(item);
    }

    // The item of the selected controller, a free one if none has it yet.
    uint8_t itemOf(const Selection& wanted) {
      uint8_t free = kEnd;
      uint8_t oldest = kEnd;
      for (uint8_t i = waiting.first(); i != kEnd; i = waiting.after(i)) {
        if (i < kFirstSelected) continue;
        if (entries[i - kFirstSelected].selection == wanted) return i;
        if (oldest == kEnd) oldest = i;
      }
      for (uint8_t i = kFirstSelected; i < kEnd && free == kEnd; ++i) {
        if (!waiting.has(i)) free = i;
      }
      const uint8_t item = free != kEnd ? free : oldest;
      entries[item - kFirstSelected] = Entry{wanted};
      return item;
    }

    void missProgram(uint8_t number) {
      program = number;
      programBank = bank;
      // They go with the program; a bank that comes later is one for the next.
      waiting.remove(0);
      waiting.remove(32);
      waiting.moveToEnd(kProgram);
    }

    // Appends what waits; false when the block is full.
    bool catchUp(uint8_t channel, MidiBlock& out) {
      while (!waiting.empty()) {
        const uint8_t item = waiting.first();
        if (out.room() < roomFor(item)) return false;
        tell(item, channel, out);
        waiting.remove(item);
      }
      if (told == selection()) return true;
      if (out.room() < 2) return false;
      select(selection(), channel, out);
      return true;
    }

    // The most messages an item takes.
    uint32_t roomFor(uint8_t item) const {
      if (item < kFirstSelected) return 3;
      const int steps = entries[item - kFirstSelected].steps;
      return 4 + static_cast<uint32_t>(steps < 0 ? -steps : steps);
    }

    void tell(uint8_t item, uint8_t channel, MidiBlock& out) {
      const auto control = static_cast<uint8_t>(0xB0 | channel);
      if (item == kProgram) {
        for (uint32_t i = 0; i < 2; ++i) {
          if (programBank[i] != kUnknown) {
            out.add(0, control, i * 32, programBank[i]);
          }
        }
        out.add(0, static_cast<uint8_t>(0xC0 | channel), program);
      } else if (item == kPressure) {
        out.add(0, static_cast<uint8_t>(0xD0 | channel), pressure);
      } else if (item == kBend) {
        out.add(0, static_cast<uint8_t>(0xE0 | channel), bend[0], bend[1]);
      } else if (item >= kFirstSelected) {
        const Entry& entry = entries[item - kFirstSelected];
        select(entry.selection, channel, out);
        const auto low = [&] {
          if (entry.low != Entry::kNothing) out.add(0, control, 38, entry.low);
        };
        if (entry.lowFirst) low();
        if (entry.high != Entry::kNothing) out.add(0, control, 6, entry.high);
        if (!entry.lowFirst) low();
        for (int i = entry.steps; i > 0; --i) out.add(0, control, 96, 0);
        for (int i = entry.steps; i < 0; ++i) out.add(0, control, 97, 0);
      } else {
        // A data entry that was meant for nothing must not reach something.
        if (isData(item)) select({}, channel, out);
        out.add(0, control, item, controls[item]);
      }
    }

    void select(const Selection& wanted, uint8_t channel, MidiBlock& out) {
      if (told == wanted) return;
      told = wanted;
      const auto control = static_cast<uint8_t>(0xB0 | channel);
      out.add(0, control, wanted.registered ? 101 : 99, wanted.high);
      out.add(0, control, wanted.registered ? 100 : 98, wanted.low);
    }
  };

  static Kind kindOf(const Midi& midi) {
    switch (midi.bytes[0] & 0xF0) {
      case 0x80:
        return Kind::noteOff;
      case 0x90:
        return midi.bytes[2] == 0 ? Kind::noteOff : Kind::noteOn;
      case 0xB0:
        return Kind::control;
      case 0xC0:
        return Kind::program;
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
  std::array<Channel, 16> channels_;
  bool waiting_ = false;
};

}  // namespace aud_host

#endif  // AUD_HOST_MIDI_HPP
