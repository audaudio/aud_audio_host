// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The C API on Windows, where the plugins are those of VST3.

#include "aud_audio_host.h"

#include <cstdlib>
#include <memory>
#include <string>

#include "aud_host_catalog_win.hpp"
#include "aud_host_text.hpp"
#include "aud_host_vst3_plugin.hpp"
#include "aud_host_workgroup.hpp"

using aud_host::Answer;
using aud_host::Catalog;
using aud_host::CatalogNews;
using aud_host::Vst3Plugin;

struct AudHostPlugin {
  std::shared_ptr<Vst3Plugin> plugin;
};

namespace {

std::string bytesOf(const uint8_t* bytes, size_t size) {
  return bytes == nullptr
             ? std::string()
             : std::string(reinterpret_cast<const char*>(bytes), size);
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
  using aud_host::json;
  std::string items;
  for (const auto& [plugin, library] : Catalog::get().list()) {
    if (!items.empty()) items += ',';
    items += "{\"format\":\"vst3\",\"id\":" + json(plugin.id) +
             ",\"name\":" + json(plugin.name) +
             ",\"maker\":" + json(plugin.maker) +
             ",\"version\":" + json(plugin.version) + ",\"warns\":false}";
  }
  Answer{AUD_HOST_OK, std::make_shared<std::string>("[" + items + "]"), {}}
      .moveTo(out);
}

int32_t aud_host_catalog_ready(void) { return Catalog::get().ready() ? 1 : 0; }

void aud_host_catalog_scan(void) { Catalog::get().look(); }

void aud_host_set_catalog_places(const char* folders, const char* cache) {
  if (folders == nullptr) return Catalog::get().setPlaces(std::nullopt);
  Catalog::Places places;
  std::string line;
  for (const char* c = folders;; ++c) {
    if (*c != '\n' && *c != 0) {
      line += *c;
      continue;
    }
    if (!line.empty()) places.folders.emplace_back(aud_host::wide(line));
    line.clear();
    if (*c == 0) break;
  }
  if (cache != nullptr) places.cache = aud_host::wide(cache);
  Catalog::get().setPlaces(std::move(places));
}

void aud_host_catalog_listen(AudHostListener listener, void* user) {
  if (listener == nullptr) return Catalog::get().listen(nullptr);
  Catalog::get().listen([listener, user](CatalogNews news) {
    listener(user,
             news == CatalogNews::ready ? AUD_HOST_EVENT_CATALOG_READY
                                        : AUD_HOST_EVENT_CATALOG,
             0);
  });
}

// ............................................................................

AudHostPlugin* aud_host_plugin_create(const char* id, const uint8_t* state,
                                      size_t size, AudHostListener listener,
                                      void* user) {
  std::optional<std::string> initial;
  if (state != nullptr) initial = bytesOf(state, size);
  auto plugin = std::make_shared<Vst3Plugin>(
      id == nullptr ? "" : id, std::move(initial), listener, user);
  plugin->load();
  return new AudHostPlugin{plugin};
}

void aud_host_plugin_destroy(AudHostPlugin* plugin) {
  plugin->plugin->close();
  delete plugin;
}

int64_t aud_host_plugin_number(AudHostPlugin* plugin) {
  return static_cast<int64_t>(plugin->plugin->number());
}

int32_t aud_host_plugin_status(AudHostPlugin* plugin) {
  return plugin->plugin->status();
}

void aud_host_plugin_error(AudHostPlugin* plugin, AudHostBytes* out) {
  plugin->plugin->error().moveTo(out);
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
  plugin->plugin->lastState().moveTo(out);
}

void aud_host_plugin_save(AudHostPlugin* plugin, int64_t token) {
  plugin->plugin->save(token);
}

void aud_host_plugin_restore(AudHostPlugin* plugin, int64_t token,
                             const uint8_t* state, size_t size) {
  plugin->plugin->restore(token, bytesOf(state, size));
}

void aud_host_plugin_params(AudHostPlugin* plugin, int64_t token,
                            int32_t first, int32_t count) {
  plugin->plugin->params(token, first, count);
}

void aud_host_plugin_set_param(AudHostPlugin* plugin, int64_t token,
                               const char* id, double position) {
  plugin->plugin->setParam(token, id == nullptr ? "" : id, position);
}

void aud_host_plugin_show_surface(AudHostPlugin* plugin, int64_t token,
                                  const char* title) {
  std::optional<std::string> above;
  if (title != nullptr) above = title;
  plugin->plugin->showSurface(token, std::move(above));
}

void aud_host_plugin_close_surface(AudHostPlugin* plugin, int64_t token) {
  plugin->plugin->closeSurface(token);
}

void aud_host_plugin_take_answer(AudHostPlugin* plugin, int64_t token,
                                 AudHostBytes* out) {
  plugin->plugin->takeAnswer(token).moveTo(out);
}

void aud_host_plugin_take_changes(AudHostPlugin* plugin, AudHostBytes* out) {
  plugin->plugin->takeChanges().moveTo(out);
}
