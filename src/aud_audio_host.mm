// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_audio_host.h"

#import <AVFoundation/AVFoundation.h>

#include "aud_host_plugin.hpp"
#include "aud_host_workgroup.hpp"

using aud_host::Answer;
using aud_host::Plugin;

struct AudHostPlugin {
  std::shared_ptr<Plugin> plugin;
};

namespace {

NSData* dataOf(const uint8_t* bytes, size_t size) {
  return bytes == nullptr ? nil : [NSData dataWithBytes:bytes length:size];
}

NSString* textOf(const char* text) {
  return (text == nullptr ? nil : [NSString stringWithUTF8String:text]) ?: @"";
}

}  // namespace

void aud_host_free_bytes(AudHostBytes* bytes) {
  free(bytes->data);
  free(bytes->message);
  *bytes = AudHostBytes{};
}

void aud_host_set_workgroup(void* workgroup) {
  aud_host::setWorkgroup(workgroup);
}

// ............................................................................

void aud_host_catalog(AudHostBytes* out) {
  @autoreleasepool {
    Answer answer;
    answer.data =
        [NSJSONSerialization dataWithJSONObject:aud_host::installed()
                                        options:0
                                          error:nil];
    answer.moveTo(out);
  }
}

int32_t aud_host_catalog_ready(void) { return 1; }

void aud_host_catalog_scan(void) {}

void aud_host_set_catalog_places(const char*, const char*) {}

void aud_host_catalog_listen(AudHostListener listener, void* user) {
  @autoreleasepool {
    // The lock lets the call return only after a listener that runs.
    static auto* mutex = new std::mutex();
    static AudHostListener current;
    static void* currentUser;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      for (NSString* name in @[
             AVAudioUnitComponentManagerRegistrationsChangedNotification,
             (__bridge NSString*)kAudioComponentRegistrationsChangedNotification
           ]) {
        [NSNotificationCenter.defaultCenter
            addObserverForName:name
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      std::lock_guard<std::mutex> lock(*mutex);
                      if (current != nullptr) {
                        current(currentUser, AUD_HOST_EVENT_CATALOG, 0);
                      }
                    }];
      }
      // The system tells of changes once somebody has asked for the list.
      (void)aud_host::installed();
    });
    std::lock_guard<std::mutex> lock(*mutex);
    current = listener;
    currentUser = user;
  }
}

// ............................................................................

AudHostPlugin* aud_host_plugin_create(const char* id, const uint8_t* state,
                                      size_t size, AudHostListener listener,
                                      void* user) {
  @autoreleasepool {
    auto plugin = std::make_shared<Plugin>(textOf(id), dataOf(state, size),
                                           listener, user);
    plugin->load();
    return new AudHostPlugin{plugin};
  }
}

void aud_host_plugin_destroy(AudHostPlugin* plugin) {
  @autoreleasepool {
    plugin->plugin->close();
    delete plugin;
  }
}

int64_t aud_host_plugin_number(AudHostPlugin* plugin) {
  return static_cast<int64_t>(plugin->plugin->number());
}

int32_t aud_host_plugin_status(AudHostPlugin* plugin) {
  return plugin->plugin->status();
}

void aud_host_plugin_error(AudHostPlugin* plugin, AudHostBytes* out) {
  @autoreleasepool {
    plugin->plugin->error().moveTo(out);
  }
}

int32_t aud_host_plugin_latency(AudHostPlugin* plugin) {
  return plugin->plugin->latency();
}

int32_t aud_host_plugin_has_surface(AudHostPlugin* plugin) {
  return plugin->plugin->hasSurface() ? 1 : 0;
}

int64_t aud_host_plugin_late_blocks(AudHostPlugin* plugin) {
  return static_cast<int64_t>(plugin->plugin->lateBlocks());
}

void aud_host_plugin_last_state(AudHostPlugin* plugin, AudHostBytes* out) {
  @autoreleasepool {
    plugin->plugin->lastState().moveTo(out);
  }
}

void aud_host_plugin_save(AudHostPlugin* plugin, int64_t token) {
  @autoreleasepool {
    plugin->plugin->save(token);
  }
}

void aud_host_plugin_restore(AudHostPlugin* plugin, int64_t token,
                             const uint8_t* state, size_t size) {
  @autoreleasepool {
    plugin->plugin->restore(token, dataOf(state, size) ?: [NSData data]);
  }
}

void aud_host_plugin_params(AudHostPlugin* plugin, int64_t token,
                            int32_t first, int32_t count) {
  @autoreleasepool {
    plugin->plugin->params(token, first, count);
  }
}

void aud_host_plugin_set_param(AudHostPlugin* plugin, int64_t token,
                               const char* id, double position) {
  @autoreleasepool {
    plugin->plugin->setParam(token, textOf(id), position);
  }
}

void aud_host_plugin_show_surface(AudHostPlugin* plugin, int64_t token,
                                  const char* title) {
  @autoreleasepool {
    plugin->plugin->showSurface(token, title == nullptr ? nil : textOf(title));
  }
}

void aud_host_plugin_close_surface(AudHostPlugin* plugin, int64_t token) {
  @autoreleasepool {
    plugin->plugin->closeSurface(token);
  }
}

void aud_host_plugin_take_answer(AudHostPlugin* plugin, int64_t token,
                                 AudHostBytes* out) {
  @autoreleasepool {
    plugin->plugin->takeAnswer(token).moveTo(out);
  }
}

void aud_host_plugin_take_changes(AudHostPlugin* plugin, AudHostBytes* out) {
  @autoreleasepool {
    plugin->plugin->takeChanges().moveTo(out);
  }
}
