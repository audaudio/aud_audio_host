// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The state of a VST3 plugin as bytes, in the layout of a .vstpreset file: the
// class of the plugin, a chunk of its processor and one of its controller.

#ifndef AUD_HOST_VST3_STATE_HPP
#define AUD_HOST_VST3_STATE_HPP

#include <optional>
#include <string>
#include <string_view>

#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/base/ibstream.h"

namespace aud_host {

struct Vst3State {
  std::string component;
  std::string controller;
};

std::string packState(std::string_view classId, const Vst3State& state);
// None when the bytes are not whole or belong to another plugin.
std::optional<Vst3State> unpackState(std::string_view classId,
                                     std::string_view bytes);

// Bytes that a plugin reads or writes, wherever in them it says.
class StateStream final
    : public Steinberg::U::Implements<
          Steinberg::U::Directly<Steinberg::IBStream>> {
 public:
  explicit StateStream(std::string bytes = {}) : bytes_(std::move(bytes)) {}
  const std::string& bytes() const { return bytes_; }

  Steinberg::tresult PLUGIN_API read(void* buffer, Steinberg::int32 size,
                                     Steinberg::int32* done) override;
  Steinberg::tresult PLUGIN_API write(void* buffer, Steinberg::int32 size,
                                      Steinberg::int32* done) override;
  Steinberg::tresult PLUGIN_API seek(Steinberg::int64 to,
                                     Steinberg::int32 mode,
                                     Steinberg::int64* at) override;
  Steinberg::tresult PLUGIN_API tell(Steinberg::int64* at) override;

 private:
  std::string bytes_;
  size_t at_ = 0;  // may lie behind the end; writing there fills the gap
};

}  // namespace aud_host

#endif  // AUD_HOST_VST3_STATE_HPP
