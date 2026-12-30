// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_vst3_window.hpp"

#include "aud_host_text.hpp"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"

using namespace Steinberg;

namespace aud_host {

namespace {

constexpr const wchar_t* kClass = L"aud.host.surface";

// Of a view that says no size.
constexpr LONG kWidth = 640;
constexpr LONG kHeight = 400;

ViewRect sizeOf(IPlugView* view) {
  ViewRect size;
  if (view->getSize(&size) != kResultOk || size.getWidth() < 1 ||
      size.getHeight() < 1) {
    return {0, 0, kWidth, kHeight};
  }
  return size;
}

}  // namespace

IPtr<IPlugView> Vst3Window::viewOf(Vst::IEditController* controller) {
  auto view = owned(controller->createView(Vst::ViewType::kEditor));
  if (view == nullptr ||
      view->isPlatformTypeSupported(kPlatformTypeHWND) != kResultTrue) {
    return nullptr;
  }
  return view;
}

std::unique_ptr<Vst3Window> Vst3Window::create(IPtr<IPlugView> view,
                                               std::function<void()> closing) {
  std::unique_ptr<Vst3Window> window(
      new Vst3Window(std::move(view), std::move(closing)));
  return window->open() ? std::move(window) : nullptr;
}

Vst3Window::Vst3Window(IPtr<IPlugView> view, std::function<void()> closing)
    : view_(std::move(view)), closing_(std::move(closing)) {}

Vst3Window::~Vst3Window() {
  if (attached_) view_->removed();
  view_->setFrame(nullptr);
  view_ = nullptr;
  if (window_ == nullptr) return;
  SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
  DestroyWindow(window_);
}

bool Vst3Window::open() {
  static const HINSTANCE own = [] {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       kClass, &module);
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.lpfnWndProc = &Vst3Window::receive;
    type.hInstance = module;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    type.lpszClassName = kClass;
    RegisterClassExW(&type);
    return module;
  }();
  const DWORD style =
      view_->canResize() == kResultTrue
          ? WS_OVERLAPPEDWINDOW
          : WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  // On the screen where the person is right now.
  RECT at{};
  GetWindowRect(GetForegroundWindow(), &at);
  window_ = CreateWindowExW(0, kClass, L"", style | WS_CLIPCHILDREN, at.left,
                            at.top, kWidth, kHeight, nullptr, nullptr, own,
                            nullptr);
  if (window_ == nullptr) return false;
  SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  scale();
  fit(sizeOf(view_));
  view_->setFrame(this);
  attached_ = view_->attached(window_, kPlatformTypeHWND) == kResultOk;
  if (!attached_) return false;
  // Some know their size only now.
  fit(sizeOf(view_));

  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST),
                  &monitor);
  GetWindowRect(window_, &at);
  const RECT& all = monitor.rcWork;
  const LONG left = (all.left + all.right - at.right + at.left) / 2;
  const LONG top = (all.top + all.bottom - at.bottom + at.top) / 2;
  SetWindowPos(window_, nullptr, std::max(all.left, left),
               std::max(all.top, top), 0, 0,
               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  return true;
}

void Vst3Window::show(const std::string& title) {
  SetWindowTextW(window_, wide(title).c_str());
  ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(window_);
}

// ............................................................................
// Sizes, in pixels of the screen

// Tells the view how large a point is on the screen of the window.
void Vst3Window::scale() {
  if (auto scaled = U::cast<IPlugViewContentScaleSupport>(view_)) {
    scaled->setContentScaleFactor(float(GetDpiForWindow(window_)) / 96);
  }
}

SIZE Vst3Window::border() const {
  RECT frame{};
  AdjustWindowRectExForDpi(&frame, DWORD(GetWindowLongW(window_, GWL_STYLE)),
                           FALSE, 0, GetDpiForWindow(window_));
  return {frame.right - frame.left, frame.bottom - frame.top};
}

void Vst3Window::fit(const ViewRect& size) {
  const SIZE more = border();
  fitting_ = true;
  SetWindowPos(window_, nullptr, 0, 0, size.getWidth() + more.cx,
               size.getHeight() + more.cy,
               SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  fitting_ = false;
}

tresult Vst3Window::resizeView(IPlugView* view, ViewRect* size) {
  if (view != view_ || size == nullptr) return kInvalidArgument;
  fit(*size);
  return view->onSize(size);
}

// While a person pulls at the frame, the view says what it can be.
void Vst3Window::constrain(WPARAM edge, RECT* frame) {
  const SIZE more = border();
  ViewRect size(0, 0, frame->right - frame->left - more.cx,
                frame->bottom - frame->top - more.cy);
  if (view_->checkSizeConstraint(&size) != kResultTrue) return;
  const LONG width = size.getWidth() + more.cx;
  const LONG height = size.getHeight() + more.cy;
  const bool left = edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT ||
                    edge == WMSZ_BOTTOMLEFT;
  const bool top =
      edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT;
  (left ? frame->left : frame->right) =
      left ? frame->right - width : frame->left + width;
  (top ? frame->top : frame->bottom) =
      top ? frame->bottom - height : frame->top + height;
}

// ............................................................................

LRESULT CALLBACK Vst3Window::receive(HWND window, UINT message, WPARAM w,
                                     LPARAM l) {
  auto* self =
      reinterpret_cast<Vst3Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  return self == nullptr ? DefWindowProcW(window, message, w, l)
                         : self->handle(message, w, l);
}

LRESULT Vst3Window::handle(UINT message, WPARAM w, LPARAM l) {
  switch (message) {
    case WM_CLOSE:
      ShowWindow(window_, SW_HIDE);
      closing_();
      return 0;
    case WM_SIZE:
      if (attached_ && !fitting_ && w != SIZE_MINIMIZED) {
        ViewRect size(0, 0, LOWORD(l), HIWORD(l));
        view_->onSize(&size);
      }
      return 0;
    case WM_SIZING:
      constrain(w, reinterpret_cast<RECT*>(l));
      return TRUE;
    case WM_SETFOCUS:
      SetFocus(GetWindow(window_, GW_CHILD));
      return 0;
    case WM_DPICHANGED: {
      const auto* frame = reinterpret_cast<const RECT*>(l);
      SetWindowPos(window_, nullptr, frame->left, frame->top, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
      scale();
      fit(sizeOf(view_));
      return 0;
    }
    default:
      return DefWindowProcW(window_, message, w, l);
  }
}

}  // namespace aud_host
