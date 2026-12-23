// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// macOS: CGL without a drawable (docs/09 "GL contexts for each OS"). Apple calls it deprecated, but it is there.

#include <dlfcn.h>

#include <OpenGL/OpenGL.h>

#include "NativeGlContext.h"
#include "milkdobs/engine/GlApi.h"

namespace milkdobs::engine {

namespace {

std::string withCglError(const char* what, CGLError code) { return std::string(what) + " (CGL: " + CGLErrorString(code) + ")"; }

class CglContext final : public NativeGlContext {
public:
  ~CglContext() override {
    if (context_ != nullptr) {
      if (CGLGetCurrentContext() == context_) {
        CGLSetCurrentContext(nullptr);
      }
      CGLReleaseContext(context_);
    }
    if (format_ != nullptr) {
      CGLReleasePixelFormat(format_);
    }
  }

  std::string init(const CglContext* root) {
    if (root != nullptr) {
      format_ = CGLRetainPixelFormat(root->format_); // contexts share objects only between the same renderers
    } else if (std::string failed = chooseFormat(); !failed.empty()) {
      return failed;
    }
    const CGLError code = CGLCreateContext(format_, root != nullptr ? root->context_ : nullptr, &context_);
    return code == kCGLNoError && context_ != nullptr ? std::string{} : withCglError("GL core context creation failed", code);
  }

  bool makeCurrent() noexcept override {
    lastCode_ = CGLSetCurrentContext(context_);
    return lastCode_ == kCGLNoError;
  }
  void doneCurrent() noexcept override { CGLSetCurrentContext(nullptr); }
  std::string lastError(const char* what) const override { return withCglError(what, lastCode_); }

private:
  std::string chooseFormat() {
    // "3.2 core" gives the newest core version the renderer has: 4.1 on every Mac of the last ten years.
    const CGLPixelFormatAttribute accelerated[] = {
        kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
        kCGLPFAColorSize,     static_cast<CGLPixelFormatAttribute>(24),
        kCGLPFAAlphaSize,     static_cast<CGLPixelFormatAttribute>(8),
        kCGLPFAAccelerated,   kCGLPFAAllowOfflineRenderers,
        static_cast<CGLPixelFormatAttribute>(0)};
    // A virtual machine may have only Apple's software renderer.
    const CGLPixelFormatAttribute any[] = {kCGLPFAOpenGLProfile,
                                           static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
                                           static_cast<CGLPixelFormatAttribute>(0)};
    CGLError code = kCGLNoError;
    for (const CGLPixelFormatAttribute* attributes : {&accelerated[0], &any[0]}) {
      GLint count = 0;
      code = CGLChoosePixelFormat(attributes, &format_, &count);
      if (code == kCGLNoError && format_ != nullptr) {
        return {};
      }
    }
    return withCglError("no GL 3.2 core pixel format", code);
  }

  CGLPixelFormatObj format_ = nullptr;
  CGLContextObj context_ = nullptr;
  CGLError lastCode_ = kCGLNoError;
};

} // namespace

std::unique_ptr<NativeGlContext> NativeGlContext::create(const NativeGlContext* root, std::string& error) {
  auto context = std::make_unique<CglContext>();
  error = context->init(static_cast<const CglContext*>(root));
  if (!error.empty()) {
    return nullptr;
  }
  return context;
}

GlProc glProcAddress(const char* name) noexcept {
  return reinterpret_cast<GlProc>(dlsym(RTLD_DEFAULT, name)); // the OpenGL framework is linked
}

} // namespace milkdobs::engine
