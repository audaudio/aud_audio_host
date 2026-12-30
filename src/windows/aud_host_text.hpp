// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Text between Windows, VST3 and Dart: UTF-16 there, UTF-8 and JSON here. What
// a plugin writes may be cut in the middle of a character.

#ifndef AUD_HOST_TEXT_HPP
#define AUD_HOST_TEXT_HPP

#include <string>
#include <string_view>

namespace aud_host {

// UTF-8 of `text`; half a character becomes U+FFFD.
std::string utf8(std::wstring_view text);
std::wstring wide(std::string_view text);

// The text of a field of `size` characters that need not end with a zero. The
// second is UTF-8 by the rules of VST3, but some plugins write the code page
// of Windows.
std::string fieldText(const char16_t* field, size_t size);
std::string fieldText(const char* field, size_t size);

// `text` as a JSON string, with its quotes, and a number as JSON.
std::string json(std::string_view text);
std::string json(double number);

// Tells the developer of the app something that the app itself cannot show.
void note(const std::string& text);

}  // namespace aud_host

#endif  // AUD_HOST_TEXT_HPP
