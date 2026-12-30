// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The one thread that all VST3 plugins of the process live on, but for their
// render calls. VST3 wants a single thread with a message loop for them, for
// their windows and their timers. The app cannot lend its own: a plugin that
// hangs would take it along, and a test has none. So one plugin that does not
// come back from a call holds up what is asked of the others, but neither the
// app nor any sound.

#ifndef AUD_HOST_UI_THREAD_HPP
#define AUD_HOST_UI_THREAD_HPP

#include <deque>
#include <functional>
#include <mutex>

namespace aud_host {

class UiThread {
 public:
  // Starts the thread with the first call.
  static UiThread& get();

  // Runs `task` after those before it, never within another one. [any thread]
  void post(std::function<void()> task) { add({std::move(task), false}); }
  // The same for a task that takes away what a plugin may stand on, its window
  // or itself. Such a task also waits while a plugin shows a menu or a dialog,
  // which is a call into it that has not returned.
  void postOutside(std::function<void()> task) { add({std::move(task), true}); }

 private:
  struct Task {
    std::function<void()> body;
    bool outside = false;
  };

  UiThread();
  void add(Task task);
  void run();
  void work(bool outside);

  std::mutex mutex_;
  std::deque<Task> tasks_;
  void* window_ = nullptr;  // takes the message that there is a task
  bool working_ = false;    // [ui]
};

}  // namespace aud_host

#endif  // AUD_HOST_UI_THREAD_HPP
