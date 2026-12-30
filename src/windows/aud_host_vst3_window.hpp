// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The surface of a VST3 plugin in a window of its own. Of the thread of the
// plugins alone.

#ifndef AUD_HOST_VST3_WINDOW_HPP
#define AUD_HOST_VST3_WINDOW_HPP

#include <functional>
#include <memory>
#include <string>

#include "aud_host_windows.hpp"
#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"

namespace aud_host {

class Vst3Window final
    : public Steinberg::U::ImplementsNonDestroyable<
          Steinberg::U::Directly<Steinberg::IPlugFrame>> {
 public:
  // The view of a controller, or null when it has none for a window.
  static Steinberg::IPtr<Steinberg::IPlugView> viewOf(
      Steinberg::Vst::IEditController* controller);

  // Puts the view into a window, which show() brings up; null when the plugin
  // does not take it. `closing` hears that a person closes the window; whoever
  // owns it ends it then.
  static std::unique_ptr<Vst3Window> create(
      Steinberg::IPtr<Steinberg::IPlugView> view,
      std::function<void()> closing);
  // The view goes before the window does.
  ~Vst3Window() override;

  // Shows the window under this title, or brings it to the front.
  void show(const std::string& title);

  Steinberg::tresult PLUGIN_API resizeView(Steinberg::IPlugView* view,
                                           Steinberg::ViewRect* size) override;

 private:
  Vst3Window(Steinberg::IPtr<Steinberg::IPlugView> view,
             std::function<void()> closing);
  bool open();
  void scale();
  // Gives the window the size that holds a view of this one.
  void fit(const Steinberg::ViewRect& size);
  void constrain(WPARAM edge, RECT* frame);
  SIZE border() const;
  static LRESULT CALLBACK receive(HWND window, UINT message, WPARAM w,
                                  LPARAM l);
  LRESULT handle(UINT message, WPARAM w, LPARAM l);

  Steinberg::IPtr<Steinberg::IPlugView> view_;
  const std::function<void()> closing_;
  HWND window_ = nullptr;
  bool attached_ = false;
  bool fitting_ = false;  // the plugin set the size and knows it
};

}  // namespace aud_host

#endif  // AUD_HOST_VST3_WINDOW_HPP
