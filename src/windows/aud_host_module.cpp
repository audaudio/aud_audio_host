// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_module.hpp"

#include <cstring>
#include <map>
#include <mutex>

#include "aud_host_text.hpp"
#include "aud_host_windows.hpp"
#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"

namespace fs = std::filesystem;
using namespace Steinberg;

namespace aud_host {

namespace {

// The folders of a bundle that hold a library for this processor.
#if defined(_M_ARM64)
constexpr const wchar_t* kFolders[] = {L"arm64-win", L"arm64x-win"};
#else
constexpr const wchar_t* kFolders[] = {L"x86_64-win"};
#endif

std::string lastError() {
  const DWORD code = GetLastError();
  wchar_t* text = nullptr;
  const DWORD size = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
  std::wstring_view words(text, size);
  while (!words.empty() && words.back() <= L' ') words.remove_suffix(1);
  std::string out = utf8(words);
  LocalFree(text);
  return out.empty() ? "Error " + std::to_string(code) : out;
}

IPluginFactory* load(const fs::path& library, std::string* error) {
  const HMODULE module = LoadLibraryExW(library.c_str(), nullptr,
                                        LOAD_WITH_ALTERED_SEARCH_PATH);
  if (module == nullptr) {
    *error = lastError();
    return nullptr;
  }
  const auto init =
      reinterpret_cast<bool (*)()>(GetProcAddress(module, "InitDll"));
  const auto make = reinterpret_cast<IPluginFactory*(PLUGIN_API*)()>(
      GetProcAddress(module, "GetPluginFactory"));
  IPluginFactory* factory =
      make == nullptr || (init != nullptr && !init()) ? nullptr : make();
  if (factory == nullptr) *error = "The file is no VST3 plugin.";
  return factory;
}

// Whether `Instrument` is one of the categories, which stand between bars.
bool isInstrument(const char* category, std::string_view subCategories) {
  if (std::strcmp(category, kVstAudioEffectClass) != 0) return false;
  while (!subCategories.empty()) {
    const size_t bar = subCategories.find('|');
    if (subCategories.substr(0, bar) == "Instrument") return true;
    if (bar == std::string_view::npos) return false;
    subCategories.remove_prefix(bar + 1);
  }
  return false;
}

// What the newest version of the factory says about the class; none for one
// that is no instrument.
std::optional<PluginClass> describe(IPluginFactory* factory, int32 index) {
  PClassInfo2 info{};
  if (const auto second = U::cast<IPluginFactory2>(factory);
      second == nullptr || second->getClassInfo2(index, &info) != kResultOk) {
    return std::nullopt;  // version 1 has no sub categories
  }
  const std::string subCategories =
      fieldText(info.subCategories, sizeof(info.subCategories));
  if (!isInstrument(info.category, subCategories)) return std::nullopt;
  PluginClass out{idOf(info.cid), fieldText(info.name, sizeof(info.name)),
                  fieldText(info.vendor, sizeof(info.vendor)),
                  fieldText(info.version, sizeof(info.version))};
  PClassInfoW words{};
  if (const auto third = U::cast<IPluginFactory3>(factory);
      third != nullptr &&
      third->getClassInfoUnicode(index, &words) == kResultOk) {
    out.name = fieldText(words.name, std::size(words.name));
    out.maker = fieldText(words.vendor, std::size(words.vendor));
    out.version = fieldText(words.version, std::size(words.version));
  }
  return out;
}

}  // namespace

std::string idOf(const TUID classId) {
  char text[33] = {};
  FUID::fromTUID(classId).toString(text);
  return text;
}

bool classIdOf(std::string_view id, TUID out) {
  if (id.size() != 32 || id.find_first_not_of("0123456789ABCDEFabcdef") !=
                             std::string_view::npos) {
    return false;
  }
  FUID uid;
  if (!uid.fromString(std::string(id).c_str())) return false;
  uid.toTUID(out);
  return true;
}

std::optional<fs::path> libraryOf(const fs::path& path) {
  std::error_code error;
  if (fs::is_regular_file(path, error)) return path;
  for (const wchar_t* folder : kFolders) {
    const fs::path library = path / L"Contents" / folder / path.filename();
    if (fs::is_regular_file(library, error)) return library;
  }
  return std::nullopt;
}

IPluginFactory* loadModule(const fs::path& library, std::string* error) {
  static auto* mutex = new std::mutex();
  static auto* loaded = new std::map<fs::path, IPluginFactory*>();
  std::lock_guard<std::mutex> lock(*mutex);
  IPluginFactory*& factory = (*loaded)[library];
  if (factory == nullptr) factory = load(library, error);
  return factory;
}

std::vector<PluginClass> instrumentsOf(IPluginFactory* factory) {
  std::vector<PluginClass> all;
  PFactoryInfo info{};
  factory->getFactoryInfo(&info);
  for (int32 i = 0; i < factory->countClasses(); ++i) {
    auto found = describe(factory, i);
    if (!found) continue;
    if (found->maker.empty()) {
      found->maker = fieldText(info.vendor, sizeof(info.vendor));
    }
    all.push_back(*found);
  }
  return all;
}

}  // namespace aud_host
