// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The C API of aud_audio_host: the instrument plugins of the device, one that
// is loaded, and the node aud.host.plugin that plays it. Dart is its only
// caller. All functions are for the control thread and none of them blocks
// for a plugin: what a plugin has to answer comes back through a listener.

#ifndef AUD_AUDIO_HOST_H
#define AUD_AUDIO_HOST_H

#include <stddef.h>
#include <stdint.h>

#include "aud_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

// The type of the node: MIDI in, stereo out.
#define AUD_HOST_PLUGIN_TYPE_ID "aud.host.plugin"

// The parameters of the node.
enum {
  // 1 mutes the plugin, which goes on playing.
  AUD_HOST_PARAM_BYPASS = 0,
};

// The string settings of the node.
enum {
  // The number of a plugin, aud_host_plugin_number(), as decimal text; empty
  // for none. A number that names no plugin leaves the node silent, so a
  // document that carries an old one still loads.
  AUD_HOST_KEY_PLUGIN = 0,
};

// What a plugin is doing.
enum {
  AUD_HOST_STATUS_LOADING = 0,
  AUD_HOST_STATUS_READY = 1,
  // The person refused the warning of macOS.
  AUD_HOST_STATUS_REFUSED = 2,
  // It did not load, its process ended, or it hangs.
  AUD_HOST_STATUS_FAILED = 3,
  AUD_HOST_STATUS_CLOSED = 4,
};

// Why something did not work.
enum {
  AUD_HOST_OK = 0,
  // The plugin is not installed.
  AUD_HOST_ERROR_MISSING = 1,
  // The person refused the warning of macOS.
  AUD_HOST_ERROR_REFUSED = 2,
  // The plugin did not load.
  AUD_HOST_ERROR_LOAD = 3,
  // The plugin takes neither stereo nor mono at the rate of the graph.
  AUD_HOST_ERROR_FORMAT = 4,
  // The process of the plugin ended.
  AUD_HOST_ERROR_ENDED = 5,
  // The plugin does not come back from a call. As the answer to a request: it
  // took too long; the plugin is still ready then, plays on if it can, and may
  // answer the next one.
  AUD_HOST_ERROR_HANGS = 6,
  // The plugin is not ready, or it was closed.
  AUD_HOST_ERROR_CLOSED = 7,
  // The state is none the plugin could have written, or none that can be kept.
  AUD_HOST_ERROR_STATE = 8,
  // The plugin has no surface, or there is no window to show it in.
  AUD_HOST_ERROR_SURFACE = 9,
  // The plugin has no such parameter.
  AUD_HOST_ERROR_PARAM = 10,
};

// What a listener hears.
enum {
  // The status changed; the value is the new one.
  AUD_HOST_EVENT_STATUS = 1,
  // A request is answered; the value is its token.
  AUD_HOST_EVENT_ANSWER = 2,
  // The plugin says that its state changed.
  AUD_HOST_EVENT_STATE = 3,
  // Parameters changed; aud_host_plugin_take_changes() has them.
  AUD_HOST_EVENT_PARAMS = 4,
  // The surface appeared (1) or went (0).
  AUD_HOST_EVENT_SURFACE = 5,
  // The list of the installed plugins changed.
  AUD_HOST_EVENT_CATALOG = 6,
  // The plugin has another list of parameters; what was read of the one before
  // is void.
  AUD_HOST_EVENT_PARAM_LIST = 7,
  // The list of the installed plugins is complete: the first look, or one that
  // was asked for, is through.
  AUD_HOST_EVENT_CATALOG_READY = 8,
};

// Called from any thread, one call at a time, never after the listener was
// taken away.
typedef void (*AudHostListener)(void* user, int32_t event, int64_t value);

// Bytes for the caller, who gives them back to aud_host_free_bytes().
typedef struct AudHostBytes {
  int32_t code;        // AUD_HOST_OK or an error
  uint32_t reserved;
  uint8_t* data;       // NULL for none
  size_t size;
  char* message;       // what the system says about an error, or NULL
} AudHostBytes;

AUD_EXPORT void aud_host_free_bytes(AudHostBytes* bytes);

// ............................................................................
// The node

// Registers aud.host.plugin with an engine.
AUD_EXPORT int32_t aud_audio_host_register(const AudHostApi* host);

// Names the workgroup of the audio device that plays (os_workgroup_t); the
// threads of the plugins join it. NULL goes back to the default output of a
// Mac, and to none on iOS. Every device has its own.
AUD_EXPORT void aud_host_set_workgroup(void* workgroup);

// ............................................................................
// The catalog

// The installed instruments that are known by now, as a JSON list; opens none
// of them.
AUD_EXPORT void aud_host_catalog(AudHostBytes* out);

// Whether that list is complete. Apple's systems keep one, so it always is
// there. Windows has none: a first look through the folders of VST3 starts
// with this call and tells of its end by AUD_HOST_EVENT_CATALOG_READY.
AUD_EXPORT int32_t aud_host_catalog_ready(void);

// Looks through the folders of VST3 again and tells of the end in the same
// way. Windows tells of most changes by itself. Elsewhere nothing happens.
AUD_EXPORT void aud_host_catalog_scan(void);

// Looks for VST3 modules in `folders`, one per line in UTF-8, and keeps what
// was found in the file `cache`, or nowhere for NULL. NULL for `folders` goes
// back to those of Windows. For tests, which must not open what is installed.
// Elsewhere nothing happens.
AUD_EXPORT void aud_host_set_catalog_places(const char* folders,
                                            const char* cache);

// Hears when a plugin is installed or removed, and when the list is complete;
// NULL ends it.
AUD_EXPORT void aud_host_catalog_listen(AudHostListener listener, void* user);

// ............................................................................
// A plugin

typedef struct AudHostPlugin AudHostPlugin;

// Starts to load the plugin `id` and returns at once. `state` is what
// aud_host_plugin_save() gave, or NULL. The plugin gets ready once a node
// has it, for the format of its graph.
AUD_EXPORT AudHostPlugin* aud_host_plugin_create(const char* id,
                                                 const uint8_t* state,
                                                 size_t size,
                                                 AudHostListener listener,
                                                 void* user);

// Closes the plugin, with its surface. Its node is silent from then on. The
// listener hears nothing any more when the call returns.
AUD_EXPORT void aud_host_plugin_destroy(AudHostPlugin* plugin);

// What the node takes as its setting.
AUD_EXPORT int64_t aud_host_plugin_number(AudHostPlugin* plugin);
AUD_EXPORT int32_t aud_host_plugin_status(AudHostPlugin* plugin);
// Why the plugin is refused or failed: the code and the words of the system.
AUD_EXPORT void aud_host_plugin_error(AudHostPlugin* plugin,
                                      AudHostBytes* out);
// The latency the plugin reports, in frames; the host adds none.
AUD_EXPORT int32_t aud_host_plugin_latency(AudHostPlugin* plugin);
AUD_EXPORT int32_t aud_host_plugin_has_surface(AudHostPlugin* plugin);
// The live blocks in which the plugin was not done in time.
AUD_EXPORT int64_t aud_host_plugin_late_blocks(AudHostPlugin* plugin);
// The last state known, also of a plugin that failed.
AUD_EXPORT void aud_host_plugin_last_state(AudHostPlugin* plugin,
                                           AudHostBytes* out);

// Requests. Each is answered once by AUD_HOST_EVENT_ANSWER with its token,
// also when the plugin fails meanwhile; aud_host_plugin_take_answer() has
// what it said. A plugin that does not come back is answered for with
// AUD_HOST_ERROR_HANGS, 8 seconds after the request, 30 for a state it is
// given and for its surface. That holds for what waits behind such a request
// as well, and what had not begun by then is not done later. macOS ends a unit
// that does not come back from a call for 10 seconds, which is
// AUD_HOST_ERROR_ENDED.
AUD_EXPORT void aud_host_plugin_save(AudHostPlugin* plugin, int64_t token);
AUD_EXPORT void aud_host_plugin_restore(AudHostPlugin* plugin, int64_t token,
                                        const uint8_t* state, size_t size);
// The parameters from `first` on, at most `count`, as JSON with the number of
// all of them.
AUD_EXPORT void aud_host_plugin_params(AudHostPlugin* plugin, int64_t token,
                                       int32_t first, int32_t count);
// Sets the parameter `id` to a place from 0 to 1.
AUD_EXPORT void aud_host_plugin_set_param(AudHostPlugin* plugin, int64_t token,
                                          const char* id, double position);
// Shows the surface under `title`, or under the name of the plugin for null.
// One that is there already takes the title and comes to the front.
AUD_EXPORT void aud_host_plugin_show_surface(AudHostPlugin* plugin,
                                             int64_t token, const char* title);
AUD_EXPORT void aud_host_plugin_close_surface(AudHostPlugin* plugin,
                                              int64_t token);
AUD_EXPORT void aud_host_plugin_take_answer(AudHostPlugin* plugin,
                                            int64_t token, AudHostBytes* out);
// The parameters that changed since the last call, as JSON.
AUD_EXPORT void aud_host_plugin_take_changes(AudHostPlugin* plugin,
                                             AudHostBytes* out);

#ifdef __cplusplus
}
#endif

#endif  // AUD_AUDIO_HOST_H
