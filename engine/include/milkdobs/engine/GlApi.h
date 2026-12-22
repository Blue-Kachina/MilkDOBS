// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The handful of GL 3.x entry points the engine itself calls (projectM resolves its own).
// opengl32.dll exports only GL 1.1, so everything newer comes from wglGetProcAddress and
// must be loaded while a context is current. GL 3.3 core contexts of one vendor driver
// return the same pointers, so one table serves all deck contexts.

#include <cstddef>
#include <cstdint>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <GL/gl.h>

namespace milkdobs::engine {

using GLsync_ = struct __GLsync*;
using GLsizeiptr_ = std::ptrdiff_t;
using GLintptr_ = std::ptrdiff_t;

namespace glc {
constexpr unsigned kFramebuffer = 0x8D40;
constexpr unsigned kReadFramebuffer = 0x8CA8;
constexpr unsigned kDrawFramebuffer = 0x8CA9;
constexpr unsigned kColorAttachment0 = 0x8CE0;
constexpr unsigned kFramebufferComplete = 0x8CD5;
constexpr unsigned kPixelPackBuffer = 0x88EB;
constexpr unsigned kStreamRead = 0x88E1;
constexpr unsigned kMapReadBit = 0x0001;
constexpr unsigned kSyncGpuCommandsComplete = 0x9117;
constexpr unsigned kSyncFlushCommandsBit = 0x00000001;
constexpr unsigned kAlreadySignaled = 0x911A;
constexpr unsigned kConditionSatisfied = 0x911C;
constexpr unsigned kTimeoutExpired = 0x911B;
constexpr unsigned kWaitFailed = 0x911D;
constexpr unsigned kTimestamp = 0x8E28;
constexpr unsigned kQueryResult = 0x8866;
constexpr unsigned kRgba8 = 0x8058;
constexpr unsigned kClampToEdge = 0x812F;
} // namespace glc

struct GlApi {
  void(WINAPI* genFramebuffers)(GLsizei, GLuint*) = nullptr;
  void(WINAPI* deleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
  void(WINAPI* bindFramebuffer)(GLenum, GLuint) = nullptr;
  void(WINAPI* framebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
  GLenum(WINAPI* checkFramebufferStatus)(GLenum) = nullptr;
  void(WINAPI* genBuffers)(GLsizei, GLuint*) = nullptr;
  void(WINAPI* deleteBuffers)(GLsizei, const GLuint*) = nullptr;
  void(WINAPI* bindBuffer)(GLenum, GLuint) = nullptr;
  void(WINAPI* bufferData)(GLenum, GLsizeiptr_, const void*, GLenum) = nullptr;
  void*(WINAPI* mapBufferRange)(GLenum, GLintptr_, GLsizeiptr_, GLbitfield) = nullptr;
  GLboolean(WINAPI* unmapBuffer)(GLenum) = nullptr;
  GLsync_(WINAPI* fenceSync)(GLenum, GLbitfield) = nullptr;
  GLenum(WINAPI* clientWaitSync)(GLsync_, GLbitfield, std::uint64_t) = nullptr;
  void(WINAPI* waitSync)(GLsync_, GLbitfield, std::uint64_t) = nullptr;
  void(WINAPI* deleteSync)(GLsync_) = nullptr;
  void(WINAPI* blitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;
  void(WINAPI* genQueries)(GLsizei, GLuint*) = nullptr;
  void(WINAPI* deleteQueries)(GLsizei, const GLuint*) = nullptr;
  void(WINAPI* queryCounter)(GLuint, GLenum) = nullptr;
  void(WINAPI* getQueryObjectui64v)(GLuint, GLenum, std::uint64_t*) = nullptr;

  /// Resolves every pointer. A context must be current on the calling thread.
  /// Returns false and names the first missing function in `missing`.
  bool load(const char*& missing);
};

} // namespace milkdobs::engine
