// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Linux: surfaceless EGL (docs/09 "GL contexts for each OS").

#include <cstdio>
#include <string_view>

#ifndef EGL_NO_X11
#define EGL_NO_X11 // no X11 headers: their macros (None, Bool, Status) break C++ code
#endif
#include <EGL/egl.h>
#include <EGL/eglext.h>

#include "NativeGlContext.h"
#include "milkdobs/engine/GlApi.h"

namespace milkdobs::engine {

namespace {

std::string withEglError(const char* what) {
  char code[16];
  std::snprintf(code, sizeof(code), "0x%04X", static_cast<unsigned>(eglGetError()));
  return std::string(what) + " (EGL " + code + ")";
}

/// `list` is separated by spaces, and may be null.
bool hasExtension(const char* list, std::string_view name) {
  std::string_view rest = list != nullptr ? list : "";
  while (!rest.empty()) {
    const std::size_t end = rest.find(' ');
    if (rest.substr(0, end) == name) {
      return true;
    }
    rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
  }
  return false;
}

/// Mesa's display that needs no X11, Wayland or DRM: a headless machine, or a session EGL cannot reach.
EGLDisplay surfacelessDisplay() {
  const char* client = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
  if (!hasExtension(client, "EGL_EXT_platform_base") || !hasExtension(client, "EGL_MESA_platform_surfaceless")) {
    return EGL_NO_DISPLAY;
  }
  const auto getDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  return getDisplay != nullptr ? getDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr) : EGL_NO_DISPLAY;
}

class EglContext final : public NativeGlContext {
public:
  ~EglContext() override {
    // Never eglTerminate(): an EGLDisplay belongs to the whole process, and OBS may use the same one.
    if (context_ != EGL_NO_CONTEXT) {
      eglBindAPI(EGL_OPENGL_API);
      if (eglGetCurrentContext() == context_) {
        doneCurrent();
      }
      eglDestroyContext(display_, context_);
    }
  }

  /// A root on `display`. Returns why not, or "".
  std::string initRoot(EGLDisplay display) {
    if (display == EGL_NO_DISPLAY) {
      return "no such EGL display";
    }
    EGLint major = 0;
    EGLint minor = 0;
    if (eglInitialize(display, &major, &minor) == EGL_FALSE) {
      return withEglError("eglInitialize failed");
    }
    const char* extensions = eglQueryString(display, EGL_EXTENSIONS);
    if (!hasExtension(extensions, "EGL_KHR_surfaceless_context")) {
      return "no EGL_KHR_surfaceless_context";
    }
    if (major == 1 && minor < 5 && !hasExtension(extensions, "EGL_KHR_create_context")) {
      return "no EGL_KHR_create_context";
    }
    // Surface type 0 matches every config: nothing is ever drawn to a surface.
    const EGLint wanted[] = {EGL_SURFACE_TYPE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                             EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLint count = 0;
    if (eglChooseConfig(display, wanted, &config_, 1, &count) == EGL_FALSE || count < 1) {
      return withEglError("no EGL config for OpenGL");
    }
    display_ = display;
    return createContext(EGL_NO_CONTEXT);
  }

  std::string initShared(const EglContext& root) {
    display_ = root.display_;
    config_ = root.config_;
    return createContext(root.context_);
  }

  bool makeCurrent() noexcept override {
    eglBindAPI(EGL_OPENGL_API); // per thread, and OpenGL ES by default
    return eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, context_) != EGL_FALSE;
  }
  void doneCurrent() noexcept override {
    eglBindAPI(EGL_OPENGL_API);
    eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  }
  std::string lastError(const char* what) const override { return withEglError(what); }

private:
  std::string createContext(EGLContext share) {
    if (eglBindAPI(EGL_OPENGL_API) == EGL_FALSE) {
      return withEglError("EGL has no desktop OpenGL");
    }
    const EGLint attribs[] = {EGL_CONTEXT_MAJOR_VERSION_KHR,
                              3,
                              EGL_CONTEXT_MINOR_VERSION_KHR,
                              3,
                              EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,
                              EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
                              EGL_NONE};
    context_ = eglCreateContext(display_, config_, share, attribs);
    return context_ != EGL_NO_CONTEXT ? std::string{} : withEglError("GL 3.3 core context creation failed");
  }

  EGLDisplay display_ = EGL_NO_DISPLAY;
  EGLConfig config_ = nullptr;
  EGLContext context_ = EGL_NO_CONTEXT;
};

} // namespace

std::unique_ptr<NativeGlContext> NativeGlContext::create(const NativeGlContext* root, std::string& error) {
  if (root != nullptr) {
    auto context = std::make_unique<EglContext>();
    error = context->initShared(*static_cast<const EglContext*>(root));
    if (!error.empty()) {
      return nullptr;
    }
    return context;
  }
  // The session's display first: it gives the graphics card OBS draws with. NVIDIA's driver has no surfaceless display.
  auto context = std::make_unique<EglContext>();
  const std::string session = context->initRoot(eglGetDisplay(EGL_DEFAULT_DISPLAY));
  if (session.empty()) {
    return context;
  }
  context = std::make_unique<EglContext>();
  const std::string headless = context->initRoot(surfacelessDisplay());
  if (headless.empty()) {
    return context;
  }
  error = "default display: " + session + "; surfaceless display: " + headless;
  return nullptr;
}

GlProc glProcAddress(const char* name) noexcept { return reinterpret_cast<GlProc>(eglGetProcAddress(name)); }

} // namespace milkdobs::engine
