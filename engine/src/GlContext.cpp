// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/engine/GlContext.h"

#include <utility>

#include "NativeGlContext.h"

namespace milkdobs::engine {

GlContext::GlContext() = default;
GlContext::~GlContext() = default;

std::unique_ptr<GlContext> GlContext::createRoot(std::string& error) { return create(nullptr, error); }

std::unique_ptr<GlContext> GlContext::createShared(const GlContext& root, std::string& error) {
  return create(&root, error);
}

std::unique_ptr<GlContext> GlContext::create(const GlContext* root, std::string& error) {
  std::unique_ptr<GlContext> self(new GlContext());
  self->native_ = NativeGlContext::create(root != nullptr ? root->native_.get() : nullptr, error);
  if (!self->native_) {
    return nullptr;
  }
  if (root != nullptr) {
    self->api_ = root->api_;
    self->renderer_ = root->renderer_;
    return self;
  }

  if (!self->makeCurrent()) {
    error = self->native_->lastError("root context could not be made current");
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
  return self;
}

bool GlContext::makeCurrent() noexcept { return native_->makeCurrent(); }

void GlContext::doneCurrent() noexcept { native_->doneCurrent(); }

} // namespace milkdobs::engine
