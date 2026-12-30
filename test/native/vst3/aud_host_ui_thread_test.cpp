// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_ui_thread.hpp"

#include <atomic>
#include <future>
#include <string>
#include <thread>

#include "aud_test.hpp"
#include "fake_unit.hpp"

using aud_host::eventually;
using aud_host::UiThread;

namespace {

// A window whose message runs a loop of its own, as a menu does.
std::atomic<bool> menuOpen{false};
constexpr UINT kMenu = WM_APP + 7;
LRESULT CALLBACK receive(HWND window, UINT message, WPARAM w, LPARAM l) {
  if (message != kMenu) return DefWindowProcW(window, message, w, l);
  menuOpen = true;
  MSG inner;
  while (menuOpen && GetMessageW(&inner, nullptr, 0, 0) > 0) {
    DispatchMessageW(&inner);
  }
  return 0;
}

}  // namespace

AUD_TEST(tasks_run_in_order_on_one_thread) {
  std::string order;
  std::promise<void> done;
  DWORD thread = 0;
  UiThread::get().post([&] {
    thread = GetCurrentThreadId();
    order += 'a';
    // Never within another one.
    UiThread::get().post([&] { order += 'd'; });
    UiThread::get().postOutside([&] {
      order += 'e';
      done.set_value();
    });
    order += 'b';
  });
  UiThread::get().postOutside([&] { order += 'c'; });
  done.get_future().wait();
  // `c` may have come before the first one ran.
  std::string own = order;
  std::erase(own, 'c');
  AUD_CHECK(own == "abde" && order.size() == 5 && order[1] == 'b');
  AUD_CHECK(thread != 0 && thread != GetCurrentThreadId());
}

AUD_TEST(a_menu_holds_up_only_what_takes_its_plugin_away) {
  std::promise<HWND> made;
  UiThread::get().post([&] {
    HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
                                  HWND_MESSAGE, nullptr, nullptr, nullptr);
    SetWindowLongPtrW(window, GWLP_WNDPROC,
                      reinterpret_cast<LONG_PTR>(&receive));
    made.set_value(window);
  });
  HWND window = made.get_future().get();
  PostMessageW(window, kMenu, 0, 0);
  AUD_CHECK(eventually([] { return menuOpen.load(); }));
  std::atomic<int> inside{0};
  std::atomic<int> outside{0};
  UiThread::get().post([&] { inside += 1; });
  AUD_CHECK(eventually([&] { return inside == 1; }));
  UiThread::get().postOutside([&] { outside += 1; });
  // What comes behind it waits as well, so the order stays.
  UiThread::get().post([&] { inside += outside; });
  usleep(100'000);
  AUD_CHECK(menuOpen && outside == 0 && inside == 1);
  menuOpen = false;
  PostMessageW(window, WM_NULL, 0, 0);
  AUD_CHECK(eventually([&] { return outside == 1 && inside == 2; }));
}
