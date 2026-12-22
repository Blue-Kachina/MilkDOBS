// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <obs-module.h>

#include <cstdint>
#include <memory>
#include <string>

namespace milkdobs::obs {

/// Registers `milkdobs_visualizer` (docs/05 "Module identity") and the cue preview that belongs to it. Call once from
/// obs_module_load.
void registerVisualizerSource();

/// What a strip has on CUE, for `milkdobs_cue_preview`.
class CuePicture {
public:
  virtual ~CuePicture() = default;
  [[nodiscard]] virtual std::uint32_t cueWidth() const noexcept = 0;
  [[nodiscard]] virtual std::uint32_t cueHeight() const noexcept = 0;
  /// OBS graphics thread. Draws the CUE deck's newest picture and, at most 15 times a second while OBS shows the strip,
  /// asks that deck for another. Draws nothing unless a cue is ready.
  virtual void drawCue() = 0;
};
/// The strip with this source UUID, or null. Not for the render path.
[[nodiscard]] std::shared_ptr<CuePicture> cuePictureOf(const std::string& stripUuid);

} // namespace milkdobs::obs
