// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_text.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>

#include "aud_host_windows.hpp"

namespace aud_host {

namespace {

std::wstring decode(UINT codePage, DWORD flags, std::string_view text) {
  const int size = static_cast<int>(text.size());
  std::wstring out(static_cast<size_t>(MultiByteToWideChar(
                       codePage, flags, text.data(), size, nullptr, 0)),
                   L'\0');
  MultiByteToWideChar(codePage, flags, text.data(), size, out.data(),
                      static_cast<int>(out.size()));
  return out;
}

}  // namespace

std::string utf8(std::wstring_view text) {
  const int size = static_cast<int>(text.size());
  std::string out(static_cast<size_t>(WideCharToMultiByte(
                      CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr,
                      nullptr)),
                  '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), size, out.data(),
                      static_cast<int>(out.size()), nullptr, nullptr);
  return out;
}

std::wstring wide(std::string_view text) { return decode(CP_UTF8, 0, text); }

std::string fieldText(const char16_t* field, size_t size) {
  size_t length = 0;
  while (length < size && field[length] != 0) length += 1;
  return utf8({reinterpret_cast<const wchar_t*>(field), length});
}

std::string fieldText(const char* field, size_t size) {
  size_t length = 0;
  while (length < size && field[length] != 0) length += 1;
  const std::string_view text(field, length);
  const std::wstring whole = decode(CP_UTF8, MB_ERR_INVALID_CHARS, text);
  return utf8(whole.empty() ? decode(CP_ACP, 0, text) : whole);
}

std::string json(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char escape[8];
      std::snprintf(escape, sizeof(escape), "\\u%04x", c);
      out += escape;
    } else {
      out += c;
    }
  }
  return out + '"';
}

std::string json(double number) {
  if (!std::isfinite(number)) return "0";
  char text[32];
  const auto end = std::to_chars(text, text + sizeof(text), number);
  return std::string(text, end.ptr);
}

void note(const std::string& text) {
  const std::string line = "aud_audio_host: " + text + "\n";
  std::fputs(line.c_str(), stderr);
  OutputDebugStringW(wide(line).c_str());
}

}  // namespace aud_host
