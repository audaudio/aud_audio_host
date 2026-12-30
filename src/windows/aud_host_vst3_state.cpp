// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_vst3_state.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>

using namespace Steinberg;

namespace aud_host {

namespace {

// The numbers of the file are little endian, as every processor that Windows
// runs on.
constexpr size_t kIdAt = 8;
constexpr size_t kIdSize = 32;
constexpr size_t kListAt = kIdAt + kIdSize;
constexpr size_t kHeader = kListAt + 8;
constexpr size_t kEntry = 4 + 8 + 8;

// What a plugin may write; more is an error of it.
constexpr size_t kLargest = size_t{1} << 30;

template <typename T>
void append(std::string& out, T value) {
  out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

template <typename T>
T numberAt(std::string_view bytes, size_t at) {
  T value;
  std::memcpy(&value, bytes.data() + at, sizeof(value));
  return value;
}

// `size` bytes from `at` on; none when they are not all there.
std::optional<std::string_view> part(std::string_view bytes, uint64_t at,
                                     uint64_t size) {
  if (at > bytes.size() || size > bytes.size() - at) return std::nullopt;
  return bytes.substr(size_t(at), size_t(size));
}

}  // namespace

std::string packState(std::string_view classId, const Vst3State& state) {
  std::string out = "VST3";
  append(out, int32_t{1});
  out += classId;
  const size_t list =
      kHeader + state.component.size() + state.controller.size();
  append(out, int64_t(list));
  out += state.component;
  out += state.controller;
  out += "List";
  append(out, int32_t{2});
  out += "Comp";
  append(out, int64_t(kHeader));
  append(out, int64_t(state.component.size()));
  out += "Cont";
  append(out, int64_t(kHeader + state.component.size()));
  append(out, int64_t(state.controller.size()));
  return out;
}

std::optional<Vst3State> unpackState(std::string_view classId,
                                     std::string_view bytes) {
  if (bytes.size() < kHeader || !bytes.starts_with("VST3") ||
      bytes.substr(kIdAt, kIdSize) != classId) {
    return std::nullopt;
  }
  const auto listAt = numberAt<uint64_t>(bytes, kListAt);
  const auto head = part(bytes, listAt, 8);
  if (!head || !head->starts_with("List")) return std::nullopt;
  const auto count = numberAt<uint32_t>(*head, 4);
  const auto list = part(bytes, listAt + 8, uint64_t{count} * kEntry);
  if (!list) return std::nullopt;
  std::optional<Vst3State> state;
  std::string controller;
  for (size_t at = 0; at < list->size(); at += kEntry) {
    const auto chunk = part(bytes, numberAt<uint64_t>(*list, at + 4),
                            numberAt<uint64_t>(*list, at + 12));
    if (!chunk) return std::nullopt;
    const std::string_view name = list->substr(at, 4);
    if (name == "Comp") state = Vst3State{std::string(*chunk), {}};
    if (name == "Cont") controller = *chunk;
  }
  if (state) state->controller = controller;
  return state;
}

// ############################################################################

tresult StateStream::read(void* buffer, int32 size, int32* done) {
  const size_t left = at_ < bytes_.size() ? bytes_.size() - at_ : 0;
  const size_t count = std::min(left, size_t(std::max<int32>(size, 0)));
  if (count > 0) std::memcpy(buffer, bytes_.data() + at_, count);
  at_ += count;
  if (done != nullptr) *done = int32(count);
  return kResultOk;
}

tresult StateStream::write(void* buffer, int32 size, int32* done) {
  if (done != nullptr) *done = 0;
  if (size < 0 || at_ + size_t(size) > kLargest) return kResultFalse;
  const size_t end = at_ + size_t(size);
  if (end > bytes_.size()) bytes_.resize(end);
  if (size > 0) std::memcpy(bytes_.data() + at_, buffer, size_t(size));
  at_ = end;
  if (done != nullptr) *done = size;
  return kResultOk;
}

tresult StateStream::seek(int64 to, int32 mode, int64* at) {
  const int64 from = mode == kIBSeekCur   ? int64(at_)
                     : mode == kIBSeekEnd ? int64(bytes_.size())
                                          : 0;
  // `from` is at most kLargest, so the sum does not run over.
  if (to > int64(kLargest) || to < -int64(kLargest) || from + to < 0 ||
      from + to > int64(kLargest)) {
    return kInvalidArgument;
  }
  at_ = size_t(from + to);
  return tell(at);
}

tresult StateStream::tell(int64* at) {
  if (at != nullptr) *at = int64(at_);
  return kResultOk;
}

}  // namespace aud_host
