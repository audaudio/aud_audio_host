// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The host as a VST3 plugin sees it: who it is, and who hears what the plugin
// announces.

#ifndef AUD_HOST_VST3_CONTEXT_HPP
#define AUD_HOST_VST3_CONTEXT_HPP

#include <memory>

#include "aud_host_vst3_plugin.hpp"
#include "public.sdk/source/vst/hosting/hostclasses.h"

namespace aud_host {

class HostContext final : public Steinberg::Vst::HostApplication {
 public:
  static HostContext& get();
  tresult PLUGIN_API getName(Steinberg::Vst::String128 name) override;
};

// Outlives the plugin if a part of it still holds it.
class ComponentHandler final
    : public Steinberg::U::Implements<
          Steinberg::U::Directly<Steinberg::Vst::IComponentHandler,
                                 Steinberg::Vst::IComponentHandler2>> {
 public:
  explicit ComponentHandler(std::weak_ptr<Vst3Plugin> plugin)
      : plugin_(std::move(plugin)) {}

  tresult PLUGIN_API beginEdit(ParamID) override {
    return Steinberg::kResultOk;
  }
  tresult PLUGIN_API performEdit(ParamID id, ParamValue value) override {
    if (auto plugin = plugin_.lock()) plugin->edited(id, value);
    return Steinberg::kResultOk;
  }
  tresult PLUGIN_API endEdit(ParamID) override { return Steinberg::kResultOk; }
  tresult PLUGIN_API restartComponent(int32 flags) override {
    if (auto plugin = plugin_.lock()) plugin->restart(flags);
    return Steinberg::kResultOk;
  }
  tresult PLUGIN_API setDirty(Steinberg::TBool state) override {
    auto plugin = plugin_.lock();
    if (plugin != nullptr && state) plugin->stateChanged();
    return Steinberg::kResultOk;
  }
  tresult PLUGIN_API requestOpenEditor(Steinberg::FIDString) override {
    return Steinberg::kNotImplemented;
  }
  tresult PLUGIN_API startGroupEdit() override { return Steinberg::kResultOk; }
  tresult PLUGIN_API finishGroupEdit() override {
    return Steinberg::kResultOk;
  }

 private:
  const std::weak_ptr<Vst3Plugin> plugin_;
};

}  // namespace aud_host

#endif  // AUD_HOST_VST3_CONTEXT_HPP
