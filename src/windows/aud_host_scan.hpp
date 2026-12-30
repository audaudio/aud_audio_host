// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// What a scan writes down: a line per plugin, its fields between tabs. The
// helper hands its result over this way, and the catalog keeps it so.

#ifndef AUD_HOST_SCAN_HPP
#define AUD_HOST_SCAN_HPP

#include <string>
#include <string_view>
#include <vector>

#include "aud_host_module.hpp"

namespace aud_host {

// The last line of a result; one without it was cut off.
constexpr std::string_view kScanEnd = "end";

std::string joinFields(const std::vector<std::string>& fields);
std::vector<std::string> splitFields(std::string_view line);

// The lines of a file; none when it cannot be read.
std::vector<std::string> readLines(const std::filesystem::path& file);
bool writeLines(const std::filesystem::path& file,
                const std::vector<std::string>& lines);

std::string classLine(const PluginClass& found);
// None when the line is no plugin.
std::optional<PluginClass> classOf(std::string_view line);

}  // namespace aud_host

#endif  // AUD_HOST_SCAN_HPP
