// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Windows: WGL on a hidden window, one window per context.

#include <mutex>

#include "NativeGlContext.h"
#include "milkdobs/engine/GlApi.h"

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

std::string withLastError(const char* what) { return std::string(what) + " (error " + std::to_string(GetLastError()) + ")"; }

class WglContext final : public NativeGlContext {
public:
  ~WglContext() override {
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

  bool init(const WglContext* root, std::string& error) {
    if (!makeWindow()) {
      error = withLastError("hidden GL window failed");
      return false;
    }
    if (root == nullptr) {
      // wglCreateContextAttribsARB can only be fetched with a context current: use a throwaway legacy one.
      HGLRC legacy = wglCreateContext(dc_);
      if (legacy == nullptr || !wglMakeCurrent(dc_, legacy)) {
        error = withLastError("legacy WGL context failed");
        if (legacy != nullptr) {
          wglDeleteContext(legacy);
        }
        return false;
      }
      createAttribs_ = reinterpret_cast<CreateAttribs>(wglGetProcAddress("wglCreateContextAttribsARB"));
      wglMakeCurrent(nullptr, nullptr);
      wglDeleteContext(legacy);
      if (createAttribs_ == nullptr) {
        error = "wglCreateContextAttribsARB is unavailable: no GL 3.3 core contexts";
        return false;
      }
      // A pixel format can be set on a window only once, so the legacy context used the root's window
      // and the real root context is made on it next (that is legal: the format is already fixed).
    } else {
      createAttribs_ = root->createAttribs_;
    }

    const int attribs[] = {kContextMajorVersion, 3, kContextMinorVersion, 3, kContextProfileMask,
                           kContextCoreProfileBit, 0};
    context_ = createAttribs_(dc_, root != nullptr ? root->context_ : nullptr, attribs);
    if (context_ == nullptr) {
      error = withLastError("GL 3.3 core context creation failed");
      return false;
    }
    return true;
  }

  bool makeCurrent() noexcept override { return wglMakeCurrent(dc_, context_) != FALSE; }
  void doneCurrent() noexcept override { wglMakeCurrent(nullptr, nullptr); }
  std::string lastError(const char* what) const override { return withLastError(what); }

private:
  bool makeWindow() {
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                              GetModuleHandleW(nullptr), nullptr);
    if (window_ == nullptr) {
      return false;
    }
    dc_ = GetDC(window_);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    const int format = ChoosePixelFormat(dc_, &pfd);
    return format != 0 && SetPixelFormat(dc_, format, &pfd) != FALSE;
  }

  using CreateAttribs = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
  HWND window_ = nullptr;
  HDC dc_ = nullptr;
  HGLRC context_ = nullptr;
  CreateAttribs createAttribs_ = nullptr;
};

} // namespace

std::unique_ptr<NativeGlContext> NativeGlContext::create(const NativeGlContext* root, std::string& error) {
  if (!registerWindowClass()) {
    error = withLastError("window class registration failed");
    return nullptr;
  }
  auto context = std::make_unique<WglContext>();
  if (!context->init(static_cast<const WglContext*>(root), error)) {
    return nullptr;
  }
  return context;
}

GlProc glProcAddress(const char* name) noexcept { return reinterpret_cast<GlProc>(wglGetProcAddress(name)); }

} // namespace milkdobs::engine
