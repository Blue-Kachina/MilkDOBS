// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>

#include "milkdobs/engine/GlApi.h"

namespace milkdobs::engine {

class NativeGlContext;

/// An off-screen OpenGL 3.3 core context (docs/02 "GL context topology", docs/09 "GL contexts for each OS"):
/// WGL on its own hidden window, surfaceless EGL on Linux, CGL without a drawable on macOS.
///
/// - createRoot() makes the share-group root. It is never current on a render thread.
/// - createShared() makes a deck context in the root's share group.
/// - Create and destroy a GlContext on the same thread: on Windows its window belongs to that thread.
///   makeCurrent()/doneCurrent() may be called on any one thread at a time.
class GlContext {
public:
  [[nodiscard]] static std::unique_ptr<GlContext> createRoot(std::string& error);
  [[nodiscard]] static std::unique_ptr<GlContext> createShared(const GlContext& root, std::string& error);

  ~GlContext();
  GlContext(const GlContext&) = delete;
  GlContext& operator=(const GlContext&) = delete;

  [[nodiscard]] bool makeCurrent() noexcept;
  void doneCurrent() noexcept;

  /// The engine's GL entry points (loaded once from the root; valid for every context in the group).
  [[nodiscard]] const GlApi& api() const noexcept { return *api_; }
  [[nodiscard]] const std::string& renderer() const noexcept { return renderer_; }

private:
  GlContext();
  static std::unique_ptr<GlContext> create(const GlContext* root, std::string& error);

  std::unique_ptr<NativeGlContext> native_;
  std::shared_ptr<GlApi> api_;
  std::string renderer_;
};

} // namespace milkdobs::engine
