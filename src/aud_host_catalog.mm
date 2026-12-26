// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The installed instruments, from the registry of the system. It knows enough
// about each of them, so none is opened.

#import <AVFoundation/AVFoundation.h>
#include <TargetConditionals.h>

#include "aud_host_plugin.hpp"

namespace aud_host {

namespace {

NSString* codeText(FourCharCode code) {
  const char bytes[5] = {char(code >> 24), char(code >> 16), char(code >> 8),
                         char(code), 0};
  for (int i = 0; i < 4; ++i) {
    if (bytes[i] < 32 || bytes[i] > 126 || bytes[i] == ':') {
      return [NSString stringWithFormat:@"0x%08x", (unsigned)code];
    }
  }
  return @(bytes);
}

bool codeOf(NSString* text, FourCharCode* out) {
  if (text.length == 10 && [text hasPrefix:@"0x"]) {
    char* end = nullptr;
    *out = static_cast<FourCharCode>(strtoul(text.UTF8String, &end, 16));
    return *end == 0;
  }
  NSData* bytes = [text dataUsingEncoding:NSASCIIStringEncoding];
  if (bytes.length != 4) return false;
  const auto* c = static_cast<const uint8_t*>(bytes.bytes);
  *out = FourCharCode(c[0]) << 24 | FourCharCode(c[1]) << 16 |
         FourCharCode(c[2]) << 8 | c[3];
  return true;
}

}  // namespace

NSString* idOf(const AudioComponentDescription& d) {
  return [@[
    codeText(d.componentType), codeText(d.componentSubType),
    codeText(d.componentManufacturer)
  ] componentsJoinedByString:@":"];
}

bool descriptionOf(NSString* id, AudioComponentDescription* out) {
  NSArray<NSString*>* parts = [id componentsSeparatedByString:@":"];
  *out = AudioComponentDescription{};
  return parts.count == 3 && codeOf(parts[0], &out->componentType) &&
         codeOf(parts[1], &out->componentSubType) &&
         codeOf(parts[2], &out->componentManufacturer);
}

NSArray<NSDictionary*>* installed() {
  AudioComponentDescription any{};
  any.componentType = kAudioUnitType_MusicDevice;
  NSMutableArray* list = [NSMutableArray array];
  bool anyVersion3 = false;
  for (AVAudioUnitComponent* component in
       [AVAudioUnitComponentManager.sharedAudioUnitComponentManager
           componentsMatchingDescription:any]) {
    const AudioComponentDescription d = component.audioComponentDescription;
    const bool version3 =
        (d.componentFlags & kAudioComponentFlag_IsV3AudioUnit) != 0;
    anyVersion3 = anyVersion3 || version3;
#if !TARGET_OS_OSX
    // The two units of version 2 that iOS has are its own building blocks.
    if (!version3) continue;
#endif
    const bool safe =
        (d.componentFlags & kAudioComponentFlag_SandboxSafe) != 0;
    [list addObject:@{
      @"format" : version3 ? @"auv3" : @"auv2",
      @"id" : idOf(d),
      @"name" : component.name ?: @"",
      @"maker" : component.manufacturerName ?: @"",
      @"version" : component.versionString ?: @"",
      @"warns" : @(!version3 && !safe),
    }];
  }
#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
  if (!anyVersion3) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      NSLog(@"aud_audio_host: this device lists no AUv3. Either none is "
            @"installed, or the app lacks the entitlement inter-app-audio; "
            @"see the README.");
    });
  }
#endif
  return list;
}

}  // namespace aud_host
