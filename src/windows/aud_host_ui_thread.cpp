// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_ui_thread.hpp"

#include <future>
#include <thread>

#include "aud_host_windows.hpp"

#include <ole2.h>

namespace aud_host {

namespace {
constexpr UINT kTask = WM_APP + 1;
}  // namespace

UiThread& UiThread::get() {
  static auto* thread = new UiThread();
  return *thread;
}

UiThread::UiThread() {
  std::promise<void> there;
  std::thread([&] {
    SetThreadDescription(GetCurrentThread(), L"aud.host.ui");
    // The windows of the plugins are sharp on every screen, whatever the app
    // is.
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    window_ = CreateWindowExW(0, L"STATIC", L"aud.host.ui", 0, 0, 0, 0, 0,
                              HWND_MESSAGE, nullptr, nullptr, nullptr);
    // A loop of a plugin, e.g. that of a menu, hands the message to the window.
    SetWindowLongPtrW(
        static_cast<HWND>(window_), GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(
            +[](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
              if (message == kTask) UiThread::get().work(false);
              return DefWindowProcW(window, message, w, l);
            }));
    there.set_value();
    run();
  }).detach();
  there.get_future().wait();
}

void UiThread::add(Task task) {
  std::lock_guard<std::mutex> lock(mutex_);
  tasks_.push_back(std::move(task));
  PostMessageW(static_cast<HWND>(window_), kTask, 0, 0);
}

void UiThread::run() {
  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.hwnd != window_) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    // Also what a loop of a plugin left.
    work(true);
  }
}

// Runs the tasks in their order; `outside` when no plugin is in a call.
void UiThread::work(bool outside) {
  if (working_) return;
  working_ = true;
  while (true) {
    std::function<void()> body;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (tasks_.empty() || (tasks_.front().outside && !outside)) break;
      body = std::move(tasks_.front().body);
      tasks_.pop_front();
    }
    body();
  }
  working_ = false;
}

}  // namespace aud_host
