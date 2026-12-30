// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_scan.hpp"

#include <algorithm>
#include <fstream>

namespace aud_host {

std::string joinFields(const std::vector<std::string>& fields) {
  std::string line;
  for (const std::string& field : fields) {
    if (!line.empty()) line += '\t';
    for (const char c : field) {
      line += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
    }
  }
  return line;
}

std::vector<std::string> splitFields(std::string_view line) {
  std::vector<std::string> fields;
  while (true) {
    const size_t tab = line.find('\t');
    fields.emplace_back(line.substr(0, tab));
    if (tab == std::string_view::npos) return fields;
    line.remove_prefix(tab + 1);
  }
}

std::vector<std::string> readLines(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::vector<std::string> lines;
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  return lines;
}

bool writeLines(const std::filesystem::path& file,
                const std::vector<std::string>& lines) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  for (const std::string& line : lines) out << line << '\n';
  out.close();
  return !out.fail();
}

std::string classLine(const PluginClass& found) {
  return joinFields(
      {"class", found.id, found.name, found.maker, found.version});
}

std::optional<PluginClass> classOf(std::string_view line) {
  const auto fields = splitFields(line);
  if (fields.size() != 5 || fields[0] != "class") return std::nullopt;
  return PluginClass{fields[1], fields[2], fields[3], fields[4]};
}

}  // namespace aud_host
