// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The parameters of a VST3 plugin in the words of the package. VST3 counts a
// value from 0 to 1 as the package does.

#include <algorithm>
#include <charconv>
#include <cmath>

#include "aud_host_text.hpp"
#include "aud_host_vst3_plugin.hpp"
#include "pluginterfaces/vst/ivstunits.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace aud_host {

namespace {

// Without what is shown to nobody, and without the meters: they move all the
// time and take no value.
bool isShown(const ParameterInfo& info) {
  return (info.flags &
          (ParameterInfo::kIsHidden | ParameterInfo::kIsReadOnly)) == 0;
}

std::string trimmed(std::string_view text) {
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  return std::string(text);
}

double inRange(double value) {
  return std::isnan(value) ? 0 : std::clamp(value, 0.0, 1.0);
}

}  // namespace

// Reads the parameters the plugin has now, with their values.
void Vst3Plugin::readList() {
  list_.clear();
  values_.clear();
  const int32 count = parts_.controller->getParameterCount();
  for (int32 i = 0; i < count; ++i) {
    ParameterInfo info{};
    if (parts_.controller->getParameterInfo(i, info) != kResultOk ||
        !isShown(info)) {
      continue;
    }
    list_.push_back({info.id, fieldText(info.title, std::size(info.title)),
                     trimmed(fieldText(info.units, std::size(info.units))),
                     info.stepCount});
    values_[info.id] = inRange(parts_.controller->getParamNormalized(info.id));
  }
}

// Asks which parameter follows which controller of MIDI, and which one is the
// program.
void Vst3Plugin::readMap() {
  auto map = std::make_shared<MidiMap>();
  auto mapping = U::cast<IMidiMapping>(parts_.controller);
  auto units = U::cast<IUnitInfo>(parts_.controller);
  for (int16 channel = 0; channel < 16; ++channel) {
    for (int16 i = 0; mapping != nullptr && i < kCountCtrlNumber; ++i) {
      ParamID id = MidiMap::kNone;
      if (mapping->getMidiControllerAssignment(0, channel, i, id) ==
          kResultTrue) {
        map->params[size_t(channel)][size_t(i)] = id;
      }
    }
    UnitID unit = kRootUnitId;
    if (units != nullptr) {
      units->getUnitByBus(kEvent, kInput, 0, channel, unit);
    }
    for (int32 i = 0; i < parts_.controller->getParameterCount(); ++i) {
      ParameterInfo info{};
      if (parts_.controller->getParameterInfo(i, info) == kResultOk &&
          (info.flags & ParameterInfo::kIsProgramChange) != 0 &&
          info.unitId == unit) {
        map->programs[size_t(channel)] = {info.id, info.stepCount};
        break;
      }
    }
  }
  edits_->setMap(map);
}

const Vst3Param* Vst3Plugin::paramOf(const std::string& id) const {
  ParamID number = 0;
  const char* end = id.data() + id.size();
  const auto read = std::from_chars(id.data(), end, number);
  if (read.ec != std::errc() || read.ptr != end) return nullptr;
  const auto it =
      std::find_if(list_.begin(), list_.end(),
                   [&](const Vst3Param& param) { return param.id == number; });
  return it == list_.end() ? nullptr : &*it;
}

std::string Vst3Plugin::describe(const Vst3Param& param) {
  const double value =
      inRange(parts_.controller->getParamNormalized(param.id));
  String128 words{};
  std::string text;
  if (parts_.controller->getParamStringByValue(param.id, value, words) ==
      kResultOk) {
    text = trimmed(fieldText(words, std::size(words)));
  } else {
    char number[32];
    std::snprintf(number, sizeof(number), "%g",
                  parts_.controller->normalizedParamToPlain(param.id, value));
    text = number;
  }
  // Some plugins put the unit into the words as well.
  if (!param.unit.empty() && text.size() > param.unit.size() &&
      text.ends_with(param.unit)) {
    text = trimmed(
        std::string_view(text).substr(0, text.size() - param.unit.size()));
  }
  return "{\"id\":" + json(std::to_string(param.id)) +
         ",\"name\":" + json(param.name) + ",\"unit\":" + json(param.unit) +
         ",\"text\":" + json(text) + ",\"position\":" + json(value) +
         ",\"steps\":" +
         std::to_string(param.stepCount > 0 ? param.stepCount + 1 : 0) + "}";
}

// ............................................................................
// Requests

void Vst3Plugin::params(int64_t token, int32_t first, int32_t count) {
  if (!request(token, answerNs)) return;
  run(token, false, [=](Vst3Plugin& self) {
    // The controller of such a plugin may know only what its processor got.
    if (self.parts_.oneObject) self.settle();
    const auto total = static_cast<int32_t>(self.list_.size());
    std::string items;
    for (int32_t i = std::max(0, first);
         i < total && int64_t{i} < int64_t{first} + count; ++i) {
      if (!items.empty()) items += ',';
      items += self.describe(self.list_[size_t(i)]);
    }
    self.answer(token, {AUD_HOST_OK,
                        std::make_shared<std::string>(
                            "{\"total\":" + std::to_string(total) +
                            ",\"params\":[" + items + "]}"),
                        {}});
  });
}

void Vst3Plugin::setParam(int64_t token, const std::string& id,
                          double position) {
  if (!request(token, answerNs)) return;
  run(token, false, [=](Vst3Plugin& self) {
    const Vst3Param* param = self.paramOf(id);
    if (param == nullptr) {
      return self.answer(token, {AUD_HOST_ERROR_PARAM, nullptr,
                                 "The plugin has no such parameter."});
    }
    const ParamID number = param->id;
    double value = inRange(position);
    if (param->stepCount > 0) {
      value = std::round(value * param->stepCount) / param->stepCount;
    }
    // The processor first: the controller may answer with another value, which
    // is the one that stays.
    self.edits_->push({number, value});
    self.values_[number] = value;
    self.parts_.controller->setParamNormalized(number, value);
    self.core_->ping();
    {
      // Whoever sets a value needs no news of it, but the state is another
      // one.
      std::lock_guard<std::mutex> lock(self.mutex_);
      self.keepSoon();
    }
    self.answer(token, {});
  });
}

// ............................................................................
// Changes

// A person or the plugin itself moved a parameter.
void Vst3Plugin::edited(ParamID id, double value) {
  edits_->push({id, value});
  core_->ping();
  changed(id);
}

// Notes the change; tick() tells of all of them together, so a parameter that
// moves all the time does not flood anybody. [any thread]
void Vst3Plugin::changed(ParamID id) {
  std::lock_guard<std::mutex> lock(mutex_);
  changes_.insert(id);
  keepSoon();
}

// What the render told: the controller does not know it yet. A meter, which
// moves all the time, is no change of the state.
void Vst3Plugin::takeNews() {
  ParamEdit edit;
  while (news_->pop(&edit)) {
    if (parts_.controller == nullptr) continue;
    parts_.controller->setParamNormalized(edit.id, inRange(edit.value));
    if (values_.contains(edit.id)) changed(edit.id);
  }
}

// The plugin has other parameters: an id may name another one now.
void Vst3Plugin::newList() {
  readList();
  // Nobody has read a list yet.
  if (status() == AUD_HOST_STATUS_LOADING) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    changes_.clear();
    changed_.clear();
  }
  tell(AUD_HOST_EVENT_PARAM_LIST, 0);
}

// Finds what changed without a word about each.
void Vst3Plugin::compareValues() {
  for (const Vst3Param& param : list_) {
    const double value =
        inRange(parts_.controller->getParamNormalized(param.id));
    if (values_[param.id] != value) changed(param.id);
  }
}

void Vst3Plugin::tellChanges(const std::set<ParamID>& changes) {
  // Asks the plugin for its words before it takes the lock.
  std::map<ParamID, std::string> described;
  for (const Vst3Param& param : list_) {
    if (!changes.contains(param.id)) continue;
    described[param.id] = describe(param);
    values_[param.id] =
        inRange(parts_.controller->getParamNormalized(param.id));
  }
  bool first = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    first = changed_.empty() && !described.empty();
    for (auto& [id, words] : described) changed_[id] = std::move(words);
  }
  // Until they are taken, further ones join them without another call.
  if (first) tell(AUD_HOST_EVENT_PARAMS, 0);
}

Answer Vst3Plugin::takeChanges() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string items;
  for (const auto& [id, words] : changed_) {
    if (!items.empty()) items += ',';
    items += words;
  }
  changed_.clear();
  return {AUD_HOST_OK,
          std::make_shared<std::string>("{\"params\":[" + items + "]}"),
          {}};
}

}  // namespace aud_host
