// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace milkdobs::core {

/// Who or what is in front, as the alpha of a preset's `sampler_subject` (docs/09 "The subject").
///
/// A picture that comes with transparency (a background-removal or chroma-key filter, a cut-out image) says so itself, and
/// is left as it is. For an opaque one this guesses: what cannot be reached from the top and the sides of the picture
/// without crossing a change of colour is the subject. That is the minimum barrier distance (Zhang et al., "Minimum Barrier
/// Salient Object Detection at 80 FPS", 2015) from those three edges; not from the bottom one, which cuts through a person.
/// Of several such shapes the largest counts, and any at least a third its size: a lamp or a picture on the wall does not.
/// It wants a background calmer than the subject. It keeps no picture of the background, so a subject may sit still.
///
/// One thread. Allocates in the constructor only.
class SubjectMatte {
public:
  static constexpr int kGrid = 128; ///< The guess is made on this many cells a side.

  SubjectMatte();

  /// Forgets the previous picture: the next guess is not blended with it.
  void reset() noexcept { havePrevious_ = false; }

  /// Whether the picture brings its own cut-out: at least 0.5% of it is see-through.
  [[nodiscard]] static bool hasCutout(std::span<const std::uint8_t> rgba) noexcept;

  /// Writes the alpha of `rgba` (size x size, RGBA8, top row first; `size` a multiple of kGrid) unless it has a cut-out.
  /// Red, green and blue stay as they are. Returns whether it guessed.
  bool apply(std::span<std::uint8_t> rgba, int size) noexcept;

  /// For the picture of another visualizer, which has no person in it: what shines is the subject, what is black is not.
  /// Writes the alpha from the brightest of red, green and blue. A picture with a cut-out keeps only what is in it.
  static void fromLight(std::span<std::uint8_t> rgba) noexcept;

private:
  static constexpr std::size_t kCells = static_cast<std::size_t>(kGrid) * kGrid;

  void shrink(std::span<const std::uint8_t> rgba, int size) noexcept;
  void addBarriers(const std::vector<float>& plane) noexcept;
  void toMatte() noexcept;
  void dropSmallShapes() noexcept;
  void blur(std::vector<float>& plane) noexcept;
  void writeAlpha(std::span<std::uint8_t> rgba, int size) const noexcept;

  std::array<std::vector<float>, 3> planes_; // 0..255
  std::vector<float> high_, low_, distance_; // of the best path to each cell, for one plane
  std::vector<float> sum_, matte_, scratch_;
  std::vector<int> shape_;           // the shape each cell belongs to; 0: none
  std::vector<std::uint32_t> queue_; // the cells of the shapes, one shape after the other
  bool havePrevious_ = false;
};

} // namespace milkdobs::core
