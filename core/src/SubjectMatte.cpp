// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/SubjectMatte.h"

#include <algorithm>
#include <cmath>

namespace milkdobs::core {

namespace {
constexpr int kN = SubjectMatte::kGrid;
constexpr int kPasses = 3;
constexpr float kFar = 1.0e6F;
/// Barriers below this (of 3 x 255) are noise, compression and soft shadows: an empty room has no subject.
constexpr float kLeastBarrier = 40.0F;
/// A bright shirt must not set a scale that a face close to the wall's colour falls below.
constexpr float kMostScale = 150.0F;
/// How much of each new guess is taken: hides flicker from camera noise, lags about two frames.
constexpr float kBlend = 0.55F;

constexpr std::size_t cell(int x, int y) noexcept {
  return static_cast<std::size_t>(y) * static_cast<std::size_t>(kN) + static_cast<std::size_t>(x);
}

float smooth(float from, float to, float v) noexcept {
  const float t = std::clamp((v - from) / (to - from), 0.0F, 1.0F);
  return t * t * (3.0F - 2.0F * t);
}
} // namespace

SubjectMatte::SubjectMatte() {
  for (auto& plane : planes_) {
    plane.resize(kCells);
  }
  for (auto* v : {&high_, &low_, &distance_, &sum_, &matte_, &scratch_}) {
    v->resize(kCells);
  }
  shape_.resize(kCells);
  queue_.resize(kCells);
}

bool SubjectMatte::hasCutout(std::span<const std::uint8_t> rgba) noexcept {
  // Every 4th pixel is plenty: a cut-out is an area.
  std::size_t clear = 0;
  std::size_t seen = 0;
  for (std::size_t i = 3; i < rgba.size(); i += 16) {
    clear += rgba[i] < 128 ? 1U : 0U;
    ++seen;
  }
  return seen > 0 && clear * 200 >= seen;
}

bool SubjectMatte::apply(std::span<std::uint8_t> rgba, int size) noexcept {
  if (size < kN || size % kN != 0 || rgba.size() != static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4) {
    return false;
  }
  if (hasCutout(rgba)) {
    havePrevious_ = false;
    return false;
  }
  shrink(rgba, size);
  std::fill(sum_.begin(), sum_.end(), 0.0F);
  for (auto& plane : planes_) {
    blur(plane); // camera noise adds up along a path
    addBarriers(plane);
  }
  toMatte();
  writeAlpha(rgba, size);
  return true;
}

void SubjectMatte::fromLight(std::span<std::uint8_t> rgba) noexcept {
  // Nothing up to 10 of 255 (a dark trail is not a subject), all from 90 on; straight in between.
  constexpr int kFrom = 10;
  constexpr int kTo = 90;
  for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
    const int light = std::max({rgba[i], rgba[i + 1], rgba[i + 2]});
    const int alpha = std::clamp((light - kFrom) * 255 / (kTo - kFrom), 0, 255);
    rgba[i + 3] = static_cast<std::uint8_t>(std::min<int>(rgba[i + 3], alpha));
  }
}

/// Each cell is the mean of 4 of its pixels.
void SubjectMatte::shrink(std::span<const std::uint8_t> rgba, int size) noexcept {
  const int step = size / kN;
  const int half = step / 2;
  for (int y = 0; y < kN; ++y) {
    for (int x = 0; x < kN; ++x) {
      const auto at = [&](int dx, int dy) {
        return (static_cast<std::size_t>(y * step + dy) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x * step + dx)) * 4;
      };
      const std::array<std::size_t, 4> from{at(0, 0), at(half, 0), at(0, half), at(half, half)};
      for (std::size_t c = 0; c < 3; ++c) {
        planes_[c][cell(x, y)] = 0.25F * static_cast<float>(rgba[from[0] + c] + rgba[from[1] + c] + rgba[from[2] + c] + rgba[from[3] + c]);
      }
    }
  }
}

/// Adds to sum_ the barrier (highest minus lowest value on the way) of the best path from the edges to each cell.
void SubjectMatte::addBarriers(const std::vector<float>& plane) noexcept {
  for (int y = 0; y < kN; ++y) {
    for (int x = 0; x < kN; ++x) {
      const std::size_t i = cell(x, y);
      high_[i] = low_[i] = plane[i];
      const bool seed = y == 0 || ((x == 0 || x == kN - 1) && y < kN * 3 / 4);
      distance_[i] = seed ? 0.0F : kFar;
    }
  }
  const auto relax = [&](std::size_t i, std::size_t from) {
    const float high = std::max(high_[from], plane[i]);
    const float low = std::min(low_[from], plane[i]);
    if (distance_[from] < kFar && high - low < distance_[i]) {
      distance_[i] = high - low;
      high_[i] = high;
      low_[i] = low;
    }
  };
  for (int pass = 0; pass < kPasses; ++pass) {
    if (pass % 2 == 0) {
      for (int y = 0; y < kN; ++y) {
        for (int x = 0; x < kN; ++x) {
          if (y > 0) {
            relax(cell(x, y), cell(x, y - 1));
          }
          if (x > 0) {
            relax(cell(x, y), cell(x - 1, y));
          }
        }
      }
    } else {
      for (int y = kN - 1; y >= 0; --y) {
        for (int x = kN - 1; x >= 0; --x) {
          if (y < kN - 1) {
            relax(cell(x, y), cell(x, y + 1));
          }
          if (x < kN - 1) {
            relax(cell(x, y), cell(x + 1, y));
          }
        }
      }
    }
  }
  for (std::size_t i = 0; i < kCells; ++i) {
    sum_[i] += distance_[i];
  }
}

void SubjectMatte::toMatte() noexcept {
  // The subject's own barrier: the 95th percentile, so a lamp or a glint does not set the scale.
  std::copy(sum_.begin(), sum_.end(), scratch_.begin());
  const auto top = scratch_.begin() + static_cast<std::ptrdiff_t>(kCells * 95 / 100);
  std::nth_element(scratch_.begin(), top, scratch_.end());
  const float scale = std::clamp(*top, kLeastBarrier * 2.0F, kMostScale);
  const float from = std::max(0.22F * scale, kLeastBarrier * 0.6F);
  const float to = std::max(0.42F * scale, kLeastBarrier * 1.2F);
  for (auto& v : sum_) {
    v = smooth(from, to, v);
  }
  blur(sum_);
  dropSmallShapes();
  for (std::size_t i = 0; i < kCells; ++i) {
    const float now = smooth(0.45F, 0.90F, sum_[i]);
    matte_[i] = havePrevious_ ? matte_[i] + (now - matte_[i]) * kBlend : now;
  }
  havePrevious_ = true;
}

/// Clears every shape in sum_ smaller than a third of the largest.
void SubjectMatte::dropSmallShapes() noexcept {
  constexpr float kIn = 0.1F; // with its soft edge
  std::fill(shape_.begin(), shape_.end(), 0);
  std::size_t largest = 0;
  std::size_t end = 0;
  int shapes = 0;
  for (std::size_t start = 0; start < kCells; ++start) {
    if (shape_[start] != 0 || sum_[start] <= kIn) {
      continue;
    }
    const std::size_t first = end;
    ++shapes;
    shape_[start] = shapes;
    queue_[end++] = static_cast<std::uint32_t>(start);
    for (std::size_t at = first; at < end; ++at) {
      const auto i = static_cast<std::size_t>(queue_[at]);
      const int x = static_cast<int>(i) % kN;
      const int y = static_cast<int>(i) / kN;
      const auto visit = [&](int nx, int ny) {
        if (nx < 0 || ny < 0 || nx >= kN || ny >= kN) {
          return;
        }
        const std::size_t n = cell(nx, ny);
        if (shape_[n] == 0 && sum_[n] > kIn) {
          shape_[n] = shapes;
          queue_[end++] = static_cast<std::uint32_t>(n);
        }
      };
      visit(x - 1, y);
      visit(x + 1, y);
      visit(x, y - 1);
      visit(x, y + 1);
    }
    largest = std::max(largest, end - first);
  }
  // The shapes lie in queue_ one after the other: measure each run, and clear the small ones.
  for (std::size_t first = 0; first < end;) {
    std::size_t last = first;
    while (last < end && shape_[queue_[last]] == shape_[queue_[first]]) {
      ++last;
    }
    if ((last - first) * 3 < largest) {
      for (std::size_t at = first; at < last; ++at) {
        sum_[queue_[at]] = 0.0F;
      }
    }
    first = last;
  }
}

/// A 3 x 3 binomial.
void SubjectMatte::blur(std::vector<float>& plane) noexcept {
  for (int y = 0; y < kN; ++y) {
    for (int x = 0; x < kN; ++x) {
      scratch_[cell(x, y)] = 0.25F * plane[cell(std::max(x - 1, 0), y)] + 0.5F * plane[cell(x, y)] +
                             0.25F * plane[cell(std::min(x + 1, kN - 1), y)];
    }
  }
  for (int y = 0; y < kN; ++y) {
    for (int x = 0; x < kN; ++x) {
      plane[cell(x, y)] = 0.25F * scratch_[cell(x, std::max(y - 1, 0))] + 0.5F * scratch_[cell(x, y)] +
                          0.25F * scratch_[cell(x, std::min(y + 1, kN - 1))];
    }
  }
}

void SubjectMatte::writeAlpha(std::span<std::uint8_t> rgba, int size) const noexcept {
  const int step = size / kN;
  const float perPixel = 1.0F / static_cast<float>(step);
  std::uint8_t* out = rgba.data() + 3;
  for (int y = 0; y < size; ++y) {
    const float gy = std::clamp((static_cast<float>(y) + 0.5F) * perPixel - 0.5F, 0.0F, static_cast<float>(kN - 1));
    const int y0 = static_cast<int>(gy);
    const int y1 = std::min(y0 + 1, kN - 1);
    const float fy = gy - static_cast<float>(y0);
    // Down the two rows, then along: `left` and `right` are the two cells around the pixel.
    const auto column = [&](int x) {
      const float a = matte_[cell(x, y0)];
      return (a + (matte_[cell(x, y1)] - a) * fy) * 255.0F + 0.5F;
    };
    for (int x = 0; x < step / 2; ++x, out += 4) {
      *out = static_cast<std::uint8_t>(column(0));
    }
    float left = column(0);
    for (int gx = 1; gx < kN; ++gx) {
      const float right = column(gx);
      const float slope = (right - left) * perPixel;
      float v = left + slope * 0.5F;
      for (int k = 0; k < step; ++k, out += 4, v += slope) {
        *out = static_cast<std::uint8_t>(std::clamp(v, 0.0F, 255.0F));
      }
      left = right;
    }
    for (int x = size - (step - step / 2); x < size; ++x, out += 4) {
      *out = static_cast<std::uint8_t>(left);
    }
  }
}

} // namespace milkdobs::core
