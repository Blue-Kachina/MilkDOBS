// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "CuePreviewSource.h"

#include <atomic>
#include <memory>

#include "VisualizerSource.h"
#include "logic/AtomicPointer.h"
#include "logic/DisplayLogic.h"

namespace milkdobs::obs {

namespace {

struct Preview {
  // The strip may go first: then this draws nothing. Swapped by update(), which OBS may run on another thread.
  AtomicPointer<std::weak_ptr<CuePicture>> strip;
};

std::atomic<const Preview*> gDrawing{nullptr}; // the one that draws; compared, never followed

void update(void* data, obs_data_t* settings) {
  static_cast<Preview*>(data)->strip.store(cuePictureOf(obs_data_get_string(settings, "strip_uuid")));
}

void* create(obs_data_t* settings, obs_source_t*) {
  auto* preview = new Preview;
  update(preview, settings);
  gDrawing.store(preview, std::memory_order_release);
  displayCounters.cuePreviews.fetch_add(1, std::memory_order_relaxed);
  return preview;
}

void destroy(void* data) {
  const Preview* self = static_cast<Preview*>(data);
  const Preview* expected = self;
  gDrawing.compare_exchange_strong(expected, nullptr);
  displayCounters.cuePreviews.fetch_sub(1, std::memory_order_relaxed);
  delete self;
}

std::shared_ptr<CuePicture> stripOf(void* data) { return static_cast<Preview*>(data)->strip.load().lock(); }

std::uint32_t width(void* data) {
  const auto strip = stripOf(data);
  return strip ? strip->cueWidth() : 0;
}
std::uint32_t height(void* data) {
  const auto strip = stripOf(data);
  return strip ? strip->cueHeight() : 0;
}

void render(void* data, gs_effect_t*) {
  if (gDrawing.load(std::memory_order_acquire) != data) {
    return;
  }
  if (const auto strip = stripOf(data)) {
    strip->drawCue();
  }
}

} // namespace

void registerCuePreviewSource() {
  static obs_source_info info{};
  info.id = kCuePreviewId;
  info.type = OBS_SOURCE_TYPE_INPUT;
  info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
  info.get_name = [](void*) { return obs_module_text("MilkDOBS.CuePreview"); };
  info.create = create;
  info.destroy = destroy;
  info.update = update;
  info.video_render = render;
  info.get_width = width;
  info.get_height = height;
  obs_register_source(&info);
}

obs_source_t* createCuePreview(const std::string& stripUuid) {
  obs_data_t* settings = obs_data_create();
  obs_data_set_string(settings, "strip_uuid", stripUuid.c_str());
  obs_source_t* source = obs_source_create_private(kCuePreviewId, "MilkDOBS cue preview", settings);
  obs_data_release(settings);
  return source;
}

} // namespace milkdobs::obs
