// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The surface of a plugin in its window.

#include <thread>

#include "aud_host_text.hpp"
#include "aud_host_vst3_rig.hpp"
#include "aud_host_windows.hpp"

using namespace aud_test;

namespace {

// The window of a surface that a person sees, or null.
HWND surfaceWindow() {
  HWND found = nullptr;
  EnumWindows(
      [](HWND window, LPARAM out) -> BOOL {
        DWORD process = 0;
        wchar_t name[32] = {};
        GetWindowThreadProcessId(window, &process);
        GetClassNameW(window, name, 32);
        if (process == GetCurrentProcessId() && IsWindowVisible(window) &&
            std::wstring(name) == L"aud.host.surface") {
          *reinterpret_cast<HWND*>(out) = window;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&found));
  return found;
}

std::string textOf(HWND window) {
  wchar_t text[128] = {};
  GetWindowTextW(window, text, 128);
  return aud_host::utf8(text);
}

SIZE sizeOf(HWND window) {
  RECT rect{};
  GetClientRect(window, &rect);
  return {rect.right, rect.bottom};
}

HWND viewOf(HWND window) { return GetWindow(window, GW_CHILD); }
HWND buttonOf(HWND window) { return GetWindow(viewOf(window), GW_CHILD); }

int32_t close(Hosted& hosted) {
  return hosted.ask([](auto* p, int64_t t) {
    aud_host_plugin_close_surface(p, t);
  }).first;
}

}  // namespace

AUD_TEST(the_surface_opens_and_a_person_closes_it) {
  Played played;
  Hosted& hosted = played.hosted;
  AUD_CHECK(aud_host_plugin_has_surface(hosted.plugin) == 1);
  std::thread user([&] {
    AUD_CHECK(hosted.show() == AUD_HOST_OK);
    HWND window = surfaceWindow();
    AUD_CHECK(window != nullptr);
    // Without a title the name of the plugin stands there.
    AUD_CHECK(textOf(window) == "Test Unit");
    AUD_CHECK(eventually(
        [&] { return hosted.count(AUD_HOST_EVENT_SURFACE, 1) == 1; }));
    // Asked for again, it is the same window, which takes another title.
    AUD_CHECK(hosted.show("Pad – Größe") == AUD_HOST_OK);
    AUD_CHECK(surfaceWindow() == window && textOf(window) == "Pad – Größe");
    AUD_CHECK(textOf(buttonOf(window)) == "Presses: 0");
    PostMessageW(window, WM_CLOSE, 0, 0);
    AUD_CHECK(eventually(
        [&] { return hosted.count(AUD_HOST_EVENT_SURFACE, 0) == 1; }));
    AUD_CHECK(!IsWindow(window));
    // And once more, closed by the app this time.
    AUD_CHECK(hosted.show() == AUD_HOST_OK);
    AUD_CHECK(close(hosted) == AUD_HOST_OK);
    AUD_CHECK(hosted.count(AUD_HOST_EVENT_SURFACE, 0) == 2);
    AUD_CHECK(surfaceWindow() == nullptr);
    AUD_CHECK(close(hosted) == AUD_HOST_OK);
    AUD_CHECK(hosted.count(AUD_HOST_EVENT_SURFACE, 0) == 2);
  });
  // The sound goes on meanwhile.
  int worst = 0;
  played.graph.play(2, [&](int block) {
    if (block % 50 == 0) played.graph.words[0] = {noteOn(60 + block / 50)};
    if (block > 20) worst = std::max(worst, played.graph.silentBlocks[0]);
  });
  user.join();
  AUD_CHECK(played.graph.late == 0 && worst == 0);
}

AUD_TEST(a_press_in_the_surface_reaches_the_sound_and_the_app) {
  Played played;
  AUD_CHECK(played.hosted.show() == AUD_HOST_OK);
  HWND window = surfaceWindow();
  SendMessageW(viewOf(window), WM_COMMAND, 0,
               reinterpret_cast<LPARAM>(buttonOf(window)));
  AUD_CHECK(textOf(buttonOf(window)) == "Presses: 1");
  AUD_CHECK(eventually([&] {
    return played.hosted.count(AUD_HOST_EVENT_STATE, 0) == 1;
  }));
  AUD_CHECK(played.hosted.state().second[48] == 1);
}

AUD_TEST(the_surface_and_its_window_have_one_size) {
  Played played;
  AUD_CHECK(played.hosted.show() == AUD_HOST_OK);
  HWND window = surfaceWindow();
  const double scale = GetDpiForWindow(window) / 96.0;
  const auto fits = [&] {
    const SIZE outside = sizeOf(window), inside = sizeOf(viewOf(window));
    return outside.cx == inside.cx && outside.cy == inside.cy;
  };
  AUD_CHECK(sizeOf(window).cx == int(320 * scale) && fits());
  // The person pulls at the frame.
  RECT frame{};
  GetWindowRect(window, &frame);
  SetWindowPos(window, nullptr, 0, 0, frame.right - frame.left + 100,
               frame.bottom - frame.top + 50, SWP_NOMOVE | SWP_NOZORDER);
  AUD_CHECK(sizeOf(window).cx == int(320 * scale) + 100 && fits());
  // Smaller than the plugin lets it be: the edge that is pulled stays behind.
  // The rectangle is the window's own, so it goes there with a message sent
  // within the process.
  for (const WPARAM edge : {WMSZ_TOPLEFT, WMSZ_BOTTOMRIGHT}) {
    RECT small{100, 100, 180, 150};
    SendMessageW(window, WM_SIZING, edge, reinterpret_cast<LPARAM>(&small));
    AUD_CHECK(small.right - small.left >= 200);
    AUD_CHECK(small.bottom - small.top >= 80);
    const bool topLeft = edge == WMSZ_TOPLEFT;
    AUD_CHECK(topLeft ? small.right == 180 && small.bottom == 150
                      : small.left == 100 && small.top == 100);
  }
  // Another screen with twice the points.
  GetWindowRect(window, &frame);
  SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(192, 192),
               reinterpret_cast<LPARAM>(&frame));
  AUD_CHECK(fits());
}

AUD_TEST(the_surface_goes_with_its_plugin) {
  {
    Played played;
    AUD_CHECK(played.hosted.show("Bass") == AUD_HOST_OK);
    AUD_CHECK(textOf(surfaceWindow()) == "Bass");
  }
  AUD_CHECK(eventually([&] { return surfaceWindow() == nullptr; }));
}

AUD_TEST(the_surface_goes_with_a_plugin_that_fails) {
  Played played(kUnitId);
  AUD_CHECK(played.hosted.show() == AUD_HOST_OK);
  played.graph.words[0] = {noteOn(2)};
  played.graph.render();
  AUD_CHECK(played.hosted.becomes(AUD_HOST_STATUS_FAILED, 1.5));
  AUD_CHECK(eventually(
      [&] { return played.hosted.count(AUD_HOST_EVENT_SURFACE, 0) == 1; }));
  AUD_CHECK(surfaceWindow() == nullptr);
}
