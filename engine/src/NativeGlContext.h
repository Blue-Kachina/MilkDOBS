// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>

namespace milkdobs::engine {

/// What GlContext needs from the OS. Exactly one GlContext.<Wgl|Egl|Cgl>.cpp is built, and it defines create() and
/// glProcAddress().
class NativeGlContext {
public:
  /// A GL 3.3 core context (macOS: 3.2 core, which gives the newest core version there is) that shares objects with
  /// `root` unless that is null. It is not current afterwards.
  [[nodiscard]] static std::unique_ptr<NativeGlContext> create(const NativeGlContext* root, std::string& error);

  NativeGlContext() = default;
  virtual ~NativeGlContext() = default;
  NativeGlContext(const NativeGlContext&) = delete;
  NativeGlContext& operator=(const NativeGlContext&) = delete;

  [[nodiscard]] virtual bool makeCurrent() noexcept = 0;
  virtual void doneCurrent() noexcept = 0;
  /// `what` with the OS's code for the call that just failed on this thread.
  [[nodiscard]] virtual std::string lastError(const char* what) const = 0;
};

} // namespace milkdobs::engine
