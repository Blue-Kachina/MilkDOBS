// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Plain logic of the dock's live pictures and the texture input: no OBS, Qt or GL, tested with the portable suite.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace milkdobs::obs {

struct PictureRect {
  float x = 0.0F;
  float y = 0.0F;
  float width = 0.0F;
  float height = 0.0F;
};

/// The part of a `width` x `height` picture that fills a frame shaped `frameWidth` : `frameHeight`, centred. Empty input
/// gives an empty part.
[[nodiscard]] inline PictureRect cropToFill(std::uint32_t width, std::uint32_t height, std::uint32_t frameWidth,
                                            std::uint32_t frameHeight) noexcept {
  if (width == 0 || height == 0 || frameWidth == 0 || frameHeight == 0) {
    return {};
  }
  const double w = width;
  const double h = height;
  const double aspect = static_cast<double>(frameWidth) / frameHeight;
  const double partWidth = std::min(w, h * aspect);
  const double partHeight = std::min(h, w / aspect);
  return {static_cast<float>((w - partWidth) / 2.0), static_cast<float>((h - partHeight) / 2.0),
          static_cast<float>(partWidth), static_cast<float>(partHeight)};
}

struct PixelRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  bool operator==(const PixelRect&) const = default;
};

/// Where a `width` x `height` picture goes, whole and centred, in a window of `cx` x `cy` pixels.
[[nodiscard]] inline PixelRect fitInside(std::uint32_t width, std::uint32_t height, std::uint32_t cx,
                                         std::uint32_t cy) noexcept {
  if (width == 0 || height == 0 || cx == 0 || cy == 0) {
    return {};
  }
  const double scale = std::min(static_cast<double>(cx) / width, static_cast<double>(cy) / height);
  const int w = std::clamp(static_cast<int>(std::lround(width * scale)), 1, static_cast<int>(cx));
  const int h = std::clamp(static_cast<int>(std::lround(height * scale)), 1, static_cast<int>(cy));
  return {(static_cast<int>(cx) - w) / 2, (static_cast<int>(cy) - h) / 2, w, h};
}

/// docs/06: the user can set 5 to 30 frames a second.
[[nodiscard]] constexpr int clampDisplayFps(int fps) noexcept { return std::clamp(fps, 5, 30); }

/// Lets at most `fps` events a second through, on OBS video time.
class FrameCap {
public:
  explicit constexpr FrameCap(int fps) noexcept : periodNs_(1'000'000'000 / fps) {}
  [[nodiscard]] bool due(std::int64_t videoNs) noexcept {
    // Half a millisecond of slack: at 60 fps every fourth frame is due for 15, not every fifth.
    if (started_ && videoNs >= last_ && videoNs - last_ < periodNs_ - 500'000) {
      return false;
    }
    started_ = true;
    last_ = videoNs;
    return true;
  }

private:
  std::int64_t periodNs_;
  std::int64_t last_ = 0;
  bool started_ = false;
};

/// For the test hook's stats line (docs/11 T35). Every display of this module, whichever strip it shows.
struct DisplayCounters {
  std::atomic<int> alive{0};           ///< obs_display objects that exist now.
  std::atomic<std::uint64_t> drawn{0}; ///< Frames they have drawn.
  std::atomic<int> cuePreviews{0};     ///< milkdobs_cue_preview sources that exist now.
};
inline DisplayCounters displayCounters;

} // namespace milkdobs::obs
