// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The take's blend curves (docs/04 section 4, docs/05 `blend_curve`) as pure maths.
// The OBS-side `milkdobs_compose.effect` evaluates the same functions on the GPU;
// these are the reference the effect is checked against, and what the Director
// and the dock's crossfader use. No GL, no OBS.

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace milkdobs::core {

/// Persisted by name in the `blend_curve` setting; never renumber or rename.
enum class TransitionKind : std::uint8_t { Crossfade, AdditiveBloom, LumaWipe, ZoomThrough, RgbSplit };

[[nodiscard]] std::string_view transitionName(TransitionKind kind) noexcept;
[[nodiscard]] std::optional<TransitionKind> parseTransition(std::string_view name) noexcept;

/// What the compositor needs for one frame of a blend at progress t = (V - V0) / B.
/// At t = 0 the picture is exactly LIVE (live 1, cue 0, every extra 0, zooms 1);
/// at t = 1 exactly CUE, so the role swap has no pop.
struct BlendWeights {
  float live = 1.0f;     ///< Weight of the LIVE picture.
  float cue = 0.0f;      ///< Weight of the CUE picture.
  float bloom = 0.0f;    ///< Additive white added on top (AdditiveBloom).
  float wipe = 0.0f;     ///< LumaWipe threshold 0..1; see lumaWipeMask().
  float liveZoom = 1.0f; ///< Scale of the LIVE picture about the centre (ZoomThrough).
  float cueZoom = 1.0f;  ///< Scale of the CUE picture.
  float rgbSplit = 0.0f; ///< Channel offset as a fraction of the width (RgbSplit).
};

/// Smoothstep ease, with t clamped to 0..1 (NaN counts as 0).
[[nodiscard]] float easeSmooth(float t) noexcept;

/// The weights at progress `t`, clamped to 0..1.
[[nodiscard]] BlendWeights evaluateBlend(TransitionKind kind, float t) noexcept;

/// LumaWipe: how much of CUE shows at a pixel of luma `luma` (0..1) when the wipe
/// is at `wipe`. 0 everywhere at wipe = 0 and 1 everywhere at wipe = 1.
[[nodiscard]] float lumaWipeMask(float luma, float wipe, float softness = 0.15f) noexcept;

/// The A/B crossfader (docs/06): equal-power gains for group A and group B at
/// position x (0 = all A, 1 = all B). gainA^2 + gainB^2 = 1 for every x.
struct CrossfaderGains {
  float a = 1.0f;
  float b = 0.0f;
};
[[nodiscard]] CrossfaderGains equalPowerCrossfade(float x) noexcept;

} // namespace milkdobs::core
