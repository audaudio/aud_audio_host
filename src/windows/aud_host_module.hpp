// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A VST3 module: a library that makes plugins, alone or in a bundle.

#ifndef AUD_HOST_MODULE_HPP
#define AUD_HOST_MODULE_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pluginterfaces/base/ipluginbase.h"

namespace aud_host {

// What a module says about a plugin; `id` is its class ID in 32 hexadecimal
// digits.
struct PluginClass {
  std::string id;
  std::string name;
  std::string maker;
  std::string version;
  bool operator==(const PluginClass&) const = default;
};

std::string idOf(const Steinberg::TUID classId);
// False for text that is no id.
bool classIdOf(std::string_view id, Steinberg::TUID out);

// The library of the module at `path`, a file or a bundle with one for this
// processor.
std::optional<std::filesystem::path> libraryOf(
    const std::filesystem::path& path);

// Loads a library and returns its factory, or null and why. A library stays
// loaded until the app ends: plugins leave threads and windows behind that
// would run into nothing.
Steinberg::IPluginFactory* loadModule(const std::filesystem::path& library,
                                      std::string* error);

// The instruments a factory makes.
std::vector<PluginClass> instrumentsOf(Steinberg::IPluginFactory* factory);

}  // namespace aud_host

#endif  // AUD_HOST_MODULE_HPP
