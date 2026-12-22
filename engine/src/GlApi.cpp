// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/engine/GlApi.h"

namespace milkdobs::engine {

namespace {

template <typename Fn>
bool resolve(Fn& out, const char* name, const char*& missing) {
  out = reinterpret_cast<Fn>(wglGetProcAddress(name));
  if (out == nullptr) {
    if (missing == nullptr) {
      missing = name;
    }
    return false;
  }
  return true;
}

} // namespace

bool GlApi::load(const char*& missing) {
  missing = nullptr;
  bool ok = true;
  ok &= resolve(genFramebuffers, "glGenFramebuffers", missing);
  ok &= resolve(deleteFramebuffers, "glDeleteFramebuffers", missing);
  ok &= resolve(bindFramebuffer, "glBindFramebuffer", missing);
  ok &= resolve(framebufferTexture2D, "glFramebufferTexture2D", missing);
  ok &= resolve(checkFramebufferStatus, "glCheckFramebufferStatus", missing);
  ok &= resolve(genBuffers, "glGenBuffers", missing);
  ok &= resolve(deleteBuffers, "glDeleteBuffers", missing);
  ok &= resolve(bindBuffer, "glBindBuffer", missing);
  ok &= resolve(bufferData, "glBufferData", missing);
  ok &= resolve(mapBufferRange, "glMapBufferRange", missing);
  ok &= resolve(unmapBuffer, "glUnmapBuffer", missing);
  ok &= resolve(fenceSync, "glFenceSync", missing);
  ok &= resolve(clientWaitSync, "glClientWaitSync", missing);
  ok &= resolve(waitSync, "glWaitSync", missing);
  ok &= resolve(deleteSync, "glDeleteSync", missing);
  ok &= resolve(blitFramebuffer, "glBlitFramebuffer", missing);
  ok &= resolve(genQueries, "glGenQueries", missing);
  ok &= resolve(deleteQueries, "glDeleteQueries", missing);
  ok &= resolve(queryCounter, "glQueryCounter", missing);
  ok &= resolve(getQueryObjectui64v, "glGetQueryObjectui64v", missing);
  return ok;
}

} // namespace milkdobs::engine
