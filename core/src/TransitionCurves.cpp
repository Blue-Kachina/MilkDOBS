// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/TransitionCurves.h"

#include <array>
#include <cmath>

namespace milkdobs::core {

namespace {

constexpr std::array<std::pair<TransitionKind, std::string_view>, 5> kNames{{
    {TransitionKind::Crossfade, "crossfade"},
    {TransitionKind::AdditiveBloom, "bloom"},
    {TransitionKind::LumaWipe, "luma_wipe"},
    {TransitionKind::ZoomThrough, "zoom_through"},
    {TransitionKind::RgbSplit, "rgb_split"},
}};

constexpr float kPi = 3.14159265358979323846f;
constexpr float kBloomPeak = 0.5f;
constexpr float kZoomReach = 1.0f;     // LIVE grows to 2x, CUE starts at 2x
constexpr float kSplitPeak = 0.04f;    // a fraction of the width

float clamp01(float t) noexcept {
  if (!(t > 0.0f)) { // also NaN
    return 0.0f;
  }
  return t > 1.0f ? 1.0f : t;
}

} // namespace

std::string_view transitionName(TransitionKind kind) noexcept {
  for (const auto& [value, name] : kNames) {
    if (value == kind) {
      return name;
    }
  }
  return "crossfade";
}

std::optional<TransitionKind> parseTransition(std::string_view name) noexcept {
  for (const auto& [value, text] : kNames) {
    if (text == name) {
      return value;
    }
  }
  return std::nullopt;
}

float easeSmooth(float t) noexcept {
  const float x = clamp01(t);
  return x * x * (3.0f - 2.0f * x);
}

BlendWeights evaluateBlend(TransitionKind kind, float t) noexcept {
  const float x = clamp01(t);
  BlendWeights w;
  if (x <= 0.0f) {
    return w; // exactly LIVE
  }
  if (x >= 1.0f) {
    w.live = 0.0f;
    w.cue = 1.0f;
    w.wipe = (kind == TransitionKind::LumaWipe) ? 1.0f : 0.0f;
    return w; // exactly CUE
  }
  const float e = easeSmooth(x);
  switch (kind) {
  case TransitionKind::Crossfade:
    w.live = 1.0f - e;
    w.cue = e;
    break;
  case TransitionKind::AdditiveBloom:
    w.live = 1.0f - e;
    w.cue = e;
    w.bloom = kBloomPeak * std::sin(kPi * e);
    break;
  case TransitionKind::LumaWipe:
    // The mask decides per pixel; both pictures are full weight.
    w.live = 1.0f;
    w.cue = 1.0f;
    w.wipe = e;
    break;
  case TransitionKind::ZoomThrough:
    w.live = 1.0f - e;
    w.cue = e;
    w.liveZoom = 1.0f + kZoomReach * e;
    w.cueZoom = 1.0f + kZoomReach * (1.0f - e);
    break;
  case TransitionKind::RgbSplit:
    w.live = 1.0f - e;
    w.cue = e;
    w.rgbSplit = kSplitPeak * std::sin(kPi * e);
    break;
  }
  return w;
}

float lumaWipeMask(float luma, float wipe, float softness) noexcept {
  const float l = clamp01(luma);
  const float w = clamp01(wipe);
  if (w <= 0.0f) {
    return 0.0f; // exact ends: no float rounding left over
  }
  if (w >= 1.0f) {
    return 1.0f;
  }
  const float s = softness > 1.0e-6f ? softness : 1.0e-6f;
  const float m = (w * (1.0f + s) - l) / s;
  return clamp01(m);
}

CrossfaderGains equalPowerCrossfade(float x) noexcept {
  const float p = clamp01(x);
  CrossfaderGains g;
  if (p <= 0.0f) {
    return g; // exact ends, no rounding of cos(pi/2)
  }
  if (p >= 1.0f) {
    g.a = 0.0f;
    g.b = 1.0f;
    return g;
  }
  g.a = std::cos(p * kPi * 0.5f);
  g.b = std::sin(p * kPi * 0.5f);
  return g;
}

} // namespace milkdobs::core
