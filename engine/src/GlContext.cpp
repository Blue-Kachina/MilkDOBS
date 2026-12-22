// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/engine/GlContext.h"

#include <mutex>

namespace milkdobs::engine {

namespace {

constexpr int kContextMajorVersion = 0x2091;
constexpr int kContextMinorVersion = 0x2092;
constexpr int kContextProfileMask = 0x9126;
constexpr int kContextCoreProfileBit = 0x00000001;
const wchar_t* const kClassName = L"MilkDOBSGlWindow";

bool registerWindowClass() {
  static std::once_flag once;
  static bool ok = false;
  std::call_once(once, [] {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    wc.style = CS_OWNDC;
    ok = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  });
  return ok;
}

std::string lastError(const char* what) { return std::string(what) + " (error " + std::to_string(GetLastError()) + ")"; }

bool makeWindow(HWND& hwnd, HDC& dc) {
  hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                         GetModuleHandleW(nullptr), nullptr);
  if (hwnd == nullptr) {
    return false;
  }
  dc = GetDC(hwnd);
  PIXELFORMATDESCRIPTOR pfd{};
  pfd.nSize = sizeof(pfd);
  pfd.nVersion = 1;
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 32;
  const int format = ChoosePixelFormat(dc, &pfd);
  return format != 0 && SetPixelFormat(dc, format, &pfd) != FALSE;
}

} // namespace

std::unique_ptr<GlContext> GlContext::createRoot(std::string& error) { return create(nullptr, error); }

std::unique_ptr<GlContext> GlContext::createShared(const GlContext& root, std::string& error) {
  return create(&root, error);
}

std::unique_ptr<GlContext> GlContext::create(const GlContext* root, std::string& error) {
  if (!registerWindowClass()) {
    error = lastError("window class registration failed");
    return nullptr;
  }
  std::unique_ptr<GlContext> self(new GlContext());
  if (!makeWindow(self->window_, self->dc_)) {
    error = lastError("hidden GL window failed");
    return nullptr;
  }

  if (root == nullptr) {
    // wglCreateContextAttribsARB can only be fetched with a context current: use a throwaway legacy one.
    HGLRC legacy = wglCreateContext(self->dc_);
    if (legacy == nullptr || !wglMakeCurrent(self->dc_, legacy)) {
      error = lastError("legacy WGL context failed");
      if (legacy != nullptr) {
        wglDeleteContext(legacy);
      }
      return nullptr;
    }
    self->createAttribs_ = reinterpret_cast<CreateAttribs>(wglGetProcAddress("wglCreateContextAttribsARB"));
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(legacy);
    if (self->createAttribs_ == nullptr) {
      error = "wglCreateContextAttribsARB is unavailable: no GL 3.3 core contexts";
      return nullptr;
    }
    // A pixel format can be set on a window only once, so the legacy context used the root's window
    // and the real root context is made on it next (that is legal: the format is already fixed).
  } else {
    self->createAttribs_ = root->createAttribs_;
    self->api_ = root->api_;
  }

  const int attribs[] = {kContextMajorVersion, 3, kContextMinorVersion, 3, kContextProfileMask,
                         kContextCoreProfileBit, 0};
  self->context_ = self->createAttribs_(self->dc_, root != nullptr ? root->context_ : nullptr, attribs);
  if (self->context_ == nullptr) {
    error = lastError("GL 3.3 core context creation failed");
    return nullptr;
  }

  if (root == nullptr) {
    if (!self->makeCurrent()) {
      error = lastError("root context could not be made current");
      return nullptr;
    }
    auto api = std::make_shared<GlApi>();
    const char* missing = nullptr;
    const bool loaded = api->load(missing);
    const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    self->renderer_ = renderer != nullptr ? renderer : "";
    self->doneCurrent();
    if (!loaded) {
      error = std::string("GL function missing: ") + (missing != nullptr ? missing : "?");
      return nullptr;
    }
    self->api_ = std::move(api);
  } else {
    self->renderer_ = root->renderer_;
  }
  return self;
}

GlContext::~GlContext() {
  if (context_ != nullptr) {
    if (wglGetCurrentContext() == context_) {
      wglMakeCurrent(nullptr, nullptr);
    }
    wglDeleteContext(context_);
  }
  if (window_ != nullptr) {
    if (dc_ != nullptr) {
      ReleaseDC(window_, dc_);
    }
    DestroyWindow(window_);
  }
}

bool GlContext::makeCurrent() noexcept { return wglMakeCurrent(dc_, context_) != FALSE; }

void GlContext::doneCurrent() noexcept { wglMakeCurrent(nullptr, nullptr); }

} // namespace milkdobs::engine
