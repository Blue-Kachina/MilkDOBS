// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <obs-module.h>

#include <array>
#include <cstdint>

#include "logic/AdapterLogic.h"
#include "milkdobs/core/TransitionCurves.h"

namespace milkdobs::obs {

/// Loads the module's effect files once for the process, so that creating a source compiles nothing. Call it at module
/// load, and freeEffects() at unload. Neither may be called with the graphics context already entered.
void loadEffects();
void freeEffects();
[[nodiscard]] bool effectsReady() noexcept;

/// Draws one strip (docs/04 section 4, docs/05 "Look"): the take, then the look effects, then fader and blackout.
/// OBS graphics thread only, except construction and destruction, which enter the graphics context themselves.
/// With a neutral look it is a single pass. The off-screen targets are made when a look effect is first used and
/// remade when the size changes, never per frame.
class Compositor {
public:
  Compositor();
  ~Compositor();
  Compositor(const Compositor&) = delete;
  Compositor& operator=(const Compositor&) = delete;

  struct Frame {
    gs_texture_t* from = nullptr; ///< Null: LIVE alone.
    gs_texture_t* live = nullptr;
    core::BlendWeights weights;   ///< `live` weighs `from` (the outgoing LIVE), `cue` weighs `live`.
    bool lumaWipe = false;
    float level = 1.0F;   ///< Colour: the fader, times an opaque blackout.
    float opacity = 1.0F; ///< Alpha: an alpha blackout.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
  };

  /// `newFrame` is true on the first draw of an OBS frame: the look (and Trails' history) advances once for each
  /// frame however many times the source is drawn.
  void draw(const Frame& frame, const LookState& look, bool newFrame);

private:
  gs_texture_t* renderLook(const Frame& frame, const LookState& look);
  static void drawTake(const Frame& frame, float level, float opacity);

  gs_texrender_t* take_ = nullptr;
  std::array<gs_texrender_t*, 2> scratch_{};
  std::array<gs_texrender_t*, 2> glow_{};
  std::array<gs_texrender_t*, 2> history_{};
  int historyIndex_ = 0;
  bool historyValid_ = false;
  gs_texture_t* lookResult_ = nullptr; // owned by one of the targets above
};

} // namespace milkdobs::obs
