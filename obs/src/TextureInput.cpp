// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TextureInput.h"

#include <graphics/vec4.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "logic/DisplayLogic.h"

namespace milkdobs::obs {

namespace {
constexpr auto kSize = static_cast<std::uint32_t>(engine::kInputTextureSize);
constexpr std::size_t kRowBytes = static_cast<std::size_t>(kSize) * 4;

/// The deck gave every slot its memory before it asked for pictures; a slot without it is left alone.
template <typename Fill>
void publish(engine::Deck& deck, const Fill& fill) noexcept {
  core::MailboxFrame& frame = deck.inputMailbox().beginWrite();
  if (frame.rgba.size() != kRowBytes * kSize) {
    return;
  }
  fill(frame.rgba.data());
  frame.width = engine::kInputTextureSize;
  frame.height = engine::kInputTextureSize;
  deck.inputMailbox().commit();
}
} // namespace

// ---------------------------------------------------------------------------------------------------------
// Worker

obs_source_t* TextureInput::strongSource() {
  const std::lock_guard lock(mutex_);
  return weak_ != nullptr ? obs_weak_source_get_source(weak_) : nullptr;
}

bool TextureInput::makeGpuObjects() {
  if (stage_[1] != nullptr) {
    return true;
  }
  obs_enter_graphics();
  target_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
  if (gs_texrender_begin(target_, kSize, kSize)) { // makes its texture now, not in video_render
    gs_texrender_end(target_);
  }
  bool ok = gs_texrender_get_texture(target_) != nullptr;
  for (auto& surface : stage_) {
    surface = gs_stagesurface_create(kSize, kSize, GS_RGBA);
    ok = ok && surface != nullptr;
  }
  if (!ok) {
    for (auto& surface : stage_) {
      gs_stagesurface_destroy(surface);
      surface = nullptr;
    }
    gs_texrender_destroy(target_);
    target_ = nullptr;
  }
  obs_leave_graphics();
  return ok;
}

void TextureInput::drop() {
  bound_.store(false, std::memory_order_release);
  key_.clear();
  obs_weak_source_t* weak = nullptr;
  {
    const std::lock_guard lock(mutex_);
    std::swap(weak, weak_);
  }
  if (weak == nullptr) {
    return;
  }
  if (obs_source_t* source = obs_weak_source_get_source(weak)) {
    obs_source_remove_active_child(parent_, source);
    obs_source_release(source);
  }
  obs_weak_source_release(weak);
}

void TextureInput::maintain(const std::string& uuid) {
  if (!uuid.empty() && uuid == key_) {
    if (obs_source_t* source = strongSource()) {
      const bool removed = obs_source_removed(source);
      obs_source_release(source);
      if (!removed) {
        return;
      }
    }
  }
  drop();
  obs_source_t* source = uuid.empty() ? nullptr : obs_get_source_by_uuid(uuid.c_str());
  if (source == nullptr) {
    return; // None, or not loaded yet, or gone: looked for again
  }
  const char* problem = nullptr;
  if (obs_source_removed(source)) {
    problem = "";
  } else if ((obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO) == 0) {
    problem = "it has no picture";
  } else if (!makeGpuObjects()) {
    problem = "OBS could not make its textures";
  } else if (!obs_source_add_active_child(parent_, source)) {
    problem = "it contains this MilkDOBS source"; // libobs walks the tree, so a loop cannot start
  }
  if (problem == nullptr) {
    {
      const std::lock_guard lock(mutex_);
      weak_ = obs_source_get_weak_source(source);
    }
    key_ = uuid;
    refused_.clear();
    const char* kind = obs_source_get_unversioned_id(source);
    const char* own = obs_source_get_unversioned_id(parent_);
    visualizer_.store(kind != nullptr && own != nullptr && std::strcmp(kind, own) == 0, std::memory_order_relaxed);
    bound_.store(true, std::memory_order_release);
    blog(LOG_INFO, "[milkdobs] %s: preset texture from '%s'", obs_source_get_name(parent_), obs_source_get_name(source));
  } else if (*problem != '\0' && refused_ != uuid) {
    refused_ = uuid;
    blog(LOG_WARNING, "[milkdobs] %s: '%s' cannot be the preset texture: %s", obs_source_get_name(parent_),
         obs_source_get_name(source), problem);
  }
  obs_source_release(source);
}

void TextureInput::release() {
  drop();
  obs_enter_graphics();
  for (auto& surface : stage_) {
    gs_stagesurface_destroy(surface);
    surface = nullptr;
  }
  gs_texrender_destroy(target_);
  target_ = nullptr;
  obs_leave_graphics();
}

void TextureInput::enumActive(obs_source_enum_proc_t callback, void* param) {
  if (obs_source_t* source = strongSource()) {
    callback(parent_, source, param);
    obs_source_release(source);
  }
}

// ---------------------------------------------------------------------------------------------------------
// Graphics thread

void TextureInput::deliver(const std::array<engine::Deck*, 2>& wanted) noexcept {
  const int staged = staged_;
  staged_ = -1;
  if (!bound_.load(std::memory_order_acquire)) {
    for (std::size_t i = 0; i < wanted.size(); ++i) {
      if (wanted[i] != nullptr && showsPicture_[i] == wanted[i]) {
        publish(*wanted[i], [](std::uint8_t* out) { std::memset(out, 0, kRowBytes * kSize); });
        showsPicture_[i] = nullptr;
      }
    }
    return;
  }
  std::uint8_t* rows = nullptr;
  std::uint32_t rowBytes = 0;
  if (staged < 0 || !gs_stagesurface_map(stage_[static_cast<std::size_t>(staged)], &rows, &rowBytes)) {
    return;
  }
  for (std::size_t i = 0; i < wanted.size(); ++i) {
    if (wanted[i] == nullptr) {
      continue;
    }
    wanted[i]->setInputIsLight(visualizer_.load(std::memory_order_relaxed));
    publish(*wanted[i], [&](std::uint8_t* out) { // top row first, as the deck wants it
      for (std::size_t y = 0; y < kSize; ++y) {
        std::memcpy(out + y * kRowBytes, rows + y * rowBytes, kRowBytes);
      }
    });
    showsPicture_[i] = wanted[i];
  }
  gs_stagesurface_unmap(stage_[static_cast<std::size_t>(staged)]);
}

void TextureInput::capture(std::uint32_t stripWidth, std::uint32_t stripHeight) {
  if (capturing_ || !bound_.load(std::memory_order_acquire)) {
    return;
  }
  obs_source_t* source = nullptr;
  {
    const std::unique_lock lock(mutex_, std::try_to_lock);
    if (lock.owns_lock() && weak_ != nullptr) {
      source = obs_weak_source_get_source(weak_);
    }
  }
  if (source == nullptr) {
    return; // the worker is changing it, or it is gone: the last picture stays until the worker says so
  }
  const PictureRect part = cropToFill(obs_source_get_width(source), obs_source_get_height(source), stripWidth, stripHeight);
  capturing_ = true;
  gs_texrender_reset(target_);
  if (part.width > 0.0F && gs_texrender_begin_with_color_space(target_, kSize, kSize, GS_CS_SRGB)) {
    // The same steps as OBS's own source screenshot: 8-bit values as they look on screen. Red, green and
    // blue come out as over black; the alpha says where the source is, which is the subject when a filter cut it out.
    const bool srgb = gs_framebuffer_srgb_enabled();
    gs_enable_framebuffer_srgb(false);
    vec4 nothing;
    vec4_zero(&nothing);
    gs_clear(GS_CLEAR_COLOR, &nothing, 0.0F, 0);
    gs_ortho(part.x, part.x + part.width, part.y, part.y + part.height, -100.0F, 100.0F);
    gs_blend_state_push();
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    obs_source_video_render(source);
    gs_blend_state_pop();
    gs_enable_framebuffer_srgb(srgb);
    gs_texrender_end(target_);
    gs_stage_texture(stage_[static_cast<std::size_t>(next_)], gs_texrender_get_texture(target_));
    staged_ = next_;
    next_ = 1 - next_;
    captures_.fetch_add(1, std::memory_order_relaxed);
  }
  capturing_ = false;
  obs_source_release(source);
}

} // namespace milkdobs::obs
