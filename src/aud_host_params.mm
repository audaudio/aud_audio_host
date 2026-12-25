// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The parameters of a unit in the words of the package: a place from 0 to 1,
// the number of steps, the value as the plugin words it and its unit.

#include <algorithm>
#include <cmath>

#include "aud_host_plugin.hpp"

namespace aud_host {

namespace {

// Whether the plugin wants the parameter on a logarithmic scale.
bool isLogarithmic(AUParameter* param) {
  const auto scale = static_cast<AudioUnitParameterOptions>(
      param.flags & kAudioUnitParameterFlag_DisplayMask);
  return scale == kAudioUnitParameterFlag_DisplayLogarithmic &&
         param.minValue > 0 && param.maxValue > param.minValue;
}

int stepsOf(AUParameter* param) {
  if (param.valueStrings.count > 1) return (int)param.valueStrings.count;
  if (param.unit == kAudioUnitParameterUnit_Boolean) return 2;
  if (param.unit == kAudioUnitParameterUnit_Indexed) {
    return std::max(0, (int)std::lround(param.maxValue - param.minValue) + 1);
  }
  return 0;
}

NSString* unitOf(AUParameter* param) {
  if (param.unitName.length > 0) return param.unitName;
  switch (param.unit) {
    case kAudioUnitParameterUnit_Percent:
      return @"%";
    case kAudioUnitParameterUnit_Seconds:
      return @"s";
    case kAudioUnitParameterUnit_Milliseconds:
      return @"ms";
    case kAudioUnitParameterUnit_Hertz:
      return @"Hz";
    case kAudioUnitParameterUnit_Decibels:
      return @"dB";
    case kAudioUnitParameterUnit_Cents:
      return @"ct";
    case kAudioUnitParameterUnit_Degrees:
      return @"°";
    case kAudioUnitParameterUnit_BPM:
      return @"bpm";
    default:
      return @"";
  }
}

NSString* textOf(AUParameter* param) {
  // Named, and not left to the plugin, which may word none for "the current".
  const AUValue value = param.value;
  if (param.valueStrings.count > 0) {
    const long index = std::lround(value - param.minValue);
    if (index >= 0 && index < (long)param.valueStrings.count) {
      return param.valueStrings[(NSUInteger)index];
    }
  }
  // A unit of version 2 may word none.
  return [param stringFromValue:&value]
             ?: [NSString stringWithFormat:@"%g", value];
}

}  // namespace

double positionOf(AUParameter* param, AUValue value) {
  const double low = param.minValue;
  const double high = param.maxValue;
  if (!(high > low)) return 0;
  const double at = std::clamp<double>(value, low, high);
  if (isLogarithmic(param)) return std::log(at / low) / std::log(high / low);
  return (at - low) / (high - low);
}

AUValue valueAt(AUParameter* param, double position) {
  const double low = param.minValue;
  const double high = param.maxValue;
  const double at = std::clamp(position, 0.0, 1.0);
  if (isLogarithmic(param)) return (AUValue)(low * std::pow(high / low, at));
  const double value = low + (high - low) * at;
  return (AUValue)(stepsOf(param) > 0 ? std::round(value) : value);
}

NSDictionary* describe(AUParameter* param) {
  NSString* unit = unitOf(param);
  NSString* text = textOf(param);
  // Some plugins put the unit into the words as well.
  if (unit.length > 0 && [text hasSuffix:unit] && text.length > unit.length) {
    text = [[text substringToIndex:text.length - unit.length]
        stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
  }
  return @{
    @"id" : param.keyPath,
    @"name" : param.displayName ?: @"",
    @"unit" : unit,
    @"text" : text,
    @"position" : @(positionOf(param, param.value)),
    @"steps" : @(stepsOf(param)),
  };
}

}  // namespace aud_host
