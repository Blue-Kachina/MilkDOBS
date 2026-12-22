// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// M4 task 3: the transition curves as reference maths for milkdobs_compose.effect. New in MilkDOBS.

#include <cmath>
#include <limits>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/TransitionCurves.h"

using namespace milkdobs::core;
using Catch::Approx;

namespace {
constexpr TransitionKind kAll[] = {TransitionKind::Crossfade, TransitionKind::AdditiveBloom, TransitionKind::LumaWipe,
                                   TransitionKind::ZoomThrough, TransitionKind::RgbSplit};
}

TEST_CASE("transition names round-trip and unknown names are rejected", "[core][curves]") {
  for (const auto kind : kAll) {
    const auto parsed = parseTransition(transitionName(kind));
    REQUIRE(parsed.has_value());
    CHECK(*parsed == kind);
  }
  CHECK(transitionName(TransitionKind::Crossfade) == "crossfade"); // the persisted default
  CHECK_FALSE(parseTransition("").has_value());
  CHECK_FALSE(parseTransition("Crossfade").has_value());
  CHECK_FALSE(parseTransition("dissolve").has_value());
}

TEST_CASE("every curve starts exactly on LIVE and ends exactly on CUE", "[core][curves]") {
  for (const auto kind : kAll) {
    const BlendWeights a = evaluateBlend(kind, 0.0f);
    CHECK(a.live == 1.0f);
    CHECK(a.cue == 0.0f);
    CHECK(a.bloom == 0.0f);
    CHECK(a.wipe == 0.0f);
    CHECK(a.liveZoom == 1.0f);
    CHECK(a.cueZoom == 1.0f);
    CHECK(a.rgbSplit == 0.0f);

    const BlendWeights b = evaluateBlend(kind, 1.0f);
    CHECK(b.live == 0.0f);
    CHECK(b.cue == 1.0f);
    CHECK(b.bloom == 0.0f);
    CHECK(b.liveZoom == 1.0f);
    CHECK(b.cueZoom == 1.0f);
    CHECK(b.rgbSplit == 0.0f);
    CHECK(b.wipe == (kind == TransitionKind::LumaWipe ? 1.0f : 0.0f));
  }
}

TEST_CASE("out-of-range and NaN progress clamp instead of misbehaving", "[core][curves]") {
  for (const auto kind : kAll) {
    const BlendWeights lo = evaluateBlend(kind, -3.0f);
    const BlendWeights nan = evaluateBlend(kind, std::numeric_limits<float>::quiet_NaN());
    const BlendWeights hi = evaluateBlend(kind, 7.0f);
    const BlendWeights inf = evaluateBlend(kind, std::numeric_limits<float>::infinity());
    CHECK(lo.live == 1.0f);
    CHECK(nan.live == 1.0f);
    CHECK(hi.cue == 1.0f);
    CHECK(inf.cue == 1.0f);
  }
  CHECK(easeSmooth(-1.0f) == 0.0f);
  CHECK(easeSmooth(2.0f) == 1.0f);
}

TEST_CASE("blend weights are monotonic and bounded for every curve", "[core][curves]") {
  for (const auto kind : kAll) {
    BlendWeights previous = evaluateBlend(kind, 0.0f);
    for (int i = 1; i <= 1000; ++i) {
      const float t = static_cast<float>(i) / 1000.0f;
      const BlendWeights w = evaluateBlend(kind, t);
      if (kind != TransitionKind::LumaWipe) {
        CHECK(w.live <= previous.live + 1e-6f); // LIVE never comes back
        CHECK(w.cue >= previous.cue - 1e-6f);   // CUE never recedes
      } else {
        CHECK(w.wipe >= previous.wipe - 1e-6f);
      }
      CHECK(w.live >= 0.0f);
      CHECK(w.live <= 1.0f);
      CHECK(w.cue >= 0.0f);
      CHECK(w.cue <= 1.0f);
      CHECK(w.bloom >= 0.0f);
      CHECK(w.rgbSplit >= 0.0f);
      CHECK(w.liveZoom >= 1.0f);
      CHECK(w.cueZoom >= 1.0f);
      previous = w;
    }
  }
}

TEST_CASE("crossfade is the smoothstep of progress and sums to one", "[core][curves]") {
  const BlendWeights half = evaluateBlend(TransitionKind::Crossfade, 0.5f);
  CHECK(half.live == Approx(0.5f));
  CHECK(half.cue == Approx(0.5f));
  for (int i = 0; i <= 100; ++i) {
    const BlendWeights w = evaluateBlend(TransitionKind::Crossfade, static_cast<float>(i) / 100.0f);
    CHECK(w.live + w.cue == Approx(1.0f).margin(1e-6));
  }
}

TEST_CASE("the extras peak mid-blend and the zoom is a through-move", "[core][curves]") {
  const BlendWeights bloom = evaluateBlend(TransitionKind::AdditiveBloom, 0.5f);
  CHECK(bloom.bloom == Approx(0.5f));
  CHECK(bloom.bloom > evaluateBlend(TransitionKind::AdditiveBloom, 0.2f).bloom);
  CHECK(bloom.bloom > evaluateBlend(TransitionKind::AdditiveBloom, 0.8f).bloom);

  const BlendWeights split = evaluateBlend(TransitionKind::RgbSplit, 0.5f);
  CHECK(split.rgbSplit > 0.0f);

  const BlendWeights zoom = evaluateBlend(TransitionKind::ZoomThrough, 0.5f);
  CHECK(zoom.liveZoom == Approx(1.5f)); // LIVE grows away,
  CHECK(zoom.cueZoom == Approx(1.5f));  // CUE shrinks in from 2x
  CHECK(evaluateBlend(TransitionKind::ZoomThrough, 0.25f).liveZoom < zoom.liveZoom);
  CHECK(evaluateBlend(TransitionKind::ZoomThrough, 0.25f).cueZoom > zoom.cueZoom);
}

TEST_CASE("luma wipe reveals CUE from dark to bright and covers the picture at the ends", "[core][curves]") {
  for (int i = 0; i <= 20; ++i) {
    const float luma = static_cast<float>(i) / 20.0f;
    CHECK(lumaWipeMask(luma, 0.0f) == 0.0f);
    CHECK(lumaWipeMask(luma, 1.0f) == 1.0f);
  }
  // Mid-wipe: dark pixels are CUE before bright ones.
  CHECK(lumaWipeMask(0.1f, 0.5f) > lumaWipeMask(0.9f, 0.5f));
  // A wider soft edge never leaves a pixel behind at wipe = 1.
  CHECK(lumaWipeMask(1.0f, 1.0f, 0.5f) == 1.0f);
  // Degenerate softness does not divide by zero.
  CHECK(std::isfinite(lumaWipeMask(0.5f, 0.5f, 0.0f)));
}

TEST_CASE("the A/B crossfader is equal power", "[core][curves]") {
  CHECK(equalPowerCrossfade(0.0f).a == 1.0f);
  CHECK(equalPowerCrossfade(0.0f).b == 0.0f);
  CHECK(equalPowerCrossfade(1.0f).a == 0.0f);
  CHECK(equalPowerCrossfade(1.0f).b == 1.0f);
  for (int i = 0; i <= 200; ++i) {
    const CrossfaderGains g = equalPowerCrossfade(static_cast<float>(i) / 200.0f);
    CHECK(g.a * g.a + g.b * g.b == Approx(1.0f).margin(1e-5));
  }
  const CrossfaderGains mid = equalPowerCrossfade(0.5f);
  CHECK(mid.a == Approx(mid.b));
  CHECK(mid.a == Approx(0.70710678f).margin(1e-5)); // -3 dB each
}

TEST_CASE("evaluation is deterministic", "[core][curves]") {
  for (const auto kind : kAll) {
    const BlendWeights a = evaluateBlend(kind, 0.37f);
    const BlendWeights b = evaluateBlend(kind, 0.37f);
    CHECK(a.live == b.live);
    CHECK(a.cue == b.cue);
    CHECK(a.bloom == b.bloom);
    CHECK(a.wipe == b.wipe);
    CHECK(a.liveZoom == b.liveZoom);
    CHECK(a.rgbSplit == b.rgbSplit);
  }
}
