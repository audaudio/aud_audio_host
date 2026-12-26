// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The parameters of a unit in the words of the package: a place from 0 to 1,
// the number of steps, the value as the plugin words it and its unit. A plugin
// may report anything, also numbers that are none.

#include <algorithm>
#include <cmath>

#include "aud_host_plugin.hpp"

namespace aud_host {

namespace {

// Whether the bounds span something to stand on.
bool hasRange(AUParameter* param) {
  return std::isfinite(param.minValue) && std::isfinite(param.maxValue) &&
         param.maxValue > param.minValue;
}

// Whether the plugin wants the parameter on a logarithmic scale.
bool isLogarithmic(AUParameter* param) {
  const auto scale = static_cast<AudioUnitParameterOptions>(
      param.flags & kAudioUnitParameterFlag_DisplayMask);
  return scale == kAudioUnitParameterFlag_DisplayLogarithmic &&
         hasRange(param) && param.minValue > 0;
}

int stepsOf(AUParameter* param) {
  if (param.valueStrings.count > 1) return (int)param.valueStrings.count;
  if (!hasRange(param)) return 0;
  if (param.unit == kAudioUnitParameterUnit_Boolean) return 2;
  if (param.unit == kAudioUnitParameterUnit_Indexed) {
    // Beyond this nobody steps, and a float no longer counts in ones.
    const double steps = std::round(double(param.maxValue) - param.minValue) + 1;
    return steps <= 1 << 24 ? int(steps) : 0;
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
  if (param.valueStrings.count > 0 && std::isfinite(value - param.minValue)) {
    const long index = std::lround(value - param.minValue);
    if (index >= 0 && index < (long)param.valueStrings.count) {
      return param.valueStrings[(NSUInteger)index];
    }
  }
  // A unit of version 2 may word none.
  return [param stringFromValue:&value]
             ?: [NSString stringWithFormat:@"%g", value];
}

// Text that JSON can carry: a plugin may cut a character in half.
NSString* clean(NSString* text) {
  if (text == nil) return @"";
  NSMutableString* whole = nil;
  for (NSUInteger i = 0; i < text.length; ++i) {
    const unichar c = [text characterAtIndex:i];
    if (!CFStringIsSurrogateHighCharacter(c) &&
        !CFStringIsSurrogateLowCharacter(c)) {
      continue;
    }
    if (CFStringIsSurrogateHighCharacter(c) && i + 1 < text.length &&
        CFStringIsSurrogateLowCharacter([text characterAtIndex:i + 1])) {
      i += 1;
      continue;
    }
    if (whole == nil) whole = [text mutableCopy];
    [whole replaceCharactersInRange:NSMakeRange(i, 1) withString:@"\uFFFD"];
  }
  return whole ?: text;
}

}  // namespace

double positionOf(AUParameter* param, AUValue value) {
  const double low = param.minValue;
  const double high = param.maxValue;
  if (!hasRange(param) || std::isnan(value)) return 0;
  const double at = std::clamp<double>(value, low, high);
  if (isLogarithmic(param)) return std::log(at / low) / std::log(high / low);
  return (at - low) / (high - low);
}

AUValue valueAt(AUParameter* param, double position) {
  const double low = param.minValue;
  const double high = param.maxValue;
  // No place to go to: it stays where it is.
  if (!hasRange(param) || std::isnan(position)) return param.value;
  const double at = std::clamp(position, 0.0, 1.0);
  if (isLogarithmic(param)) return (AUValue)(low * std::pow(high / low, at));
  const double value = low + (high - low) * at;
  return (AUValue)(stepsOf(param) > 0 ? std::round(value) : value);
}

NSDictionary* describe(AUParameter* param) {
  NSString* unit = clean(unitOf(param));
  NSString* text = clean(textOf(param));
  // Some plugins put the unit into the words as well.
  if (unit.length > 0 && [text hasSuffix:unit] && text.length > unit.length) {
    text = [[text substringToIndex:text.length - unit.length]
        stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
  }
  return @{
    @"id" : clean(param.keyPath),
    @"name" : clean(param.displayName),
    @"unit" : unit,
    @"text" : text,
    @"position" : @(positionOf(param, param.value)),
    @"steps" : @(stepsOf(param)),
  };
}

}  // namespace aud_host
