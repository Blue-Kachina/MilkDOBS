// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The handful of GL 3.x entry points the engine itself calls (projectM resolves its own).
// GL 1.1 functions are linked. Everything newer is looked up by name (glProcAddress) and must be loaded
// while a context is current: opengl32.dll exports only GL 1.1. GL 3.3 core contexts of one vendor driver
// return the same pointers, so one table serves all deck contexts.

#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <GL/gl.h>
#define MILKDOBS_GL_CALL WINAPI
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#define MILKDOBS_GL_CALL
#else
#include <GL/gl.h>
#define MILKDOBS_GL_CALL
#endif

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

using GlProc = void (*)();

/// The driver's function of that name, or null. A context must be current. One implementation per OS: GlContext.*.cpp.
[[nodiscard]] GlProc glProcAddress(const char* name) noexcept;

struct GlApi {
  void(MILKDOBS_GL_CALL* genFramebuffers)(GLsizei, GLuint*) = nullptr;
  void(MILKDOBS_GL_CALL* deleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
  void(MILKDOBS_GL_CALL* bindFramebuffer)(GLenum, GLuint) = nullptr;
  void(MILKDOBS_GL_CALL* framebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
  GLenum(MILKDOBS_GL_CALL* checkFramebufferStatus)(GLenum) = nullptr;
  void(MILKDOBS_GL_CALL* genBuffers)(GLsizei, GLuint*) = nullptr;
  void(MILKDOBS_GL_CALL* deleteBuffers)(GLsizei, const GLuint*) = nullptr;
  void(MILKDOBS_GL_CALL* bindBuffer)(GLenum, GLuint) = nullptr;
  void(MILKDOBS_GL_CALL* bufferData)(GLenum, GLsizeiptr_, const void*, GLenum) = nullptr;
  void*(MILKDOBS_GL_CALL* mapBufferRange)(GLenum, GLintptr_, GLsizeiptr_, GLbitfield) = nullptr;
  GLboolean(MILKDOBS_GL_CALL* unmapBuffer)(GLenum) = nullptr;
  GLsync_(MILKDOBS_GL_CALL* fenceSync)(GLenum, GLbitfield) = nullptr;
  GLenum(MILKDOBS_GL_CALL* clientWaitSync)(GLsync_, GLbitfield, std::uint64_t) = nullptr;
  void(MILKDOBS_GL_CALL* waitSync)(GLsync_, GLbitfield, std::uint64_t) = nullptr;
  void(MILKDOBS_GL_CALL* deleteSync)(GLsync_) = nullptr;
  void(MILKDOBS_GL_CALL* blitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;
  void(MILKDOBS_GL_CALL* genQueries)(GLsizei, GLuint*) = nullptr;
  void(MILKDOBS_GL_CALL* deleteQueries)(GLsizei, const GLuint*) = nullptr;
  void(MILKDOBS_GL_CALL* queryCounter)(GLuint, GLenum) = nullptr;
  void(MILKDOBS_GL_CALL* getQueryObjectui64v)(GLuint, GLenum, std::uint64_t*) = nullptr;

  /// Resolves every pointer. A context must be current on the calling thread.
  /// Returns false and names the first missing function in `missing`.
  bool load(const char*& missing);
};

} // namespace milkdobs::engine
