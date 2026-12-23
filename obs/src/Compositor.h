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
/// draw() is for the OBS graphics thread only and creates no texture. Construction, destruction and prepare() enter the
/// graphics context themselves. With a neutral look it is a single pass and has no off-screen targets.
class Compositor {
public:
  Compositor();
  ~Compositor();
  Compositor(const Compositor&) = delete;
  Compositor& operator=(const Compositor&) = delete;

  /// Makes the off-screen targets that `look` needs at w x h, if any are missing. The source's worker calls it BEFORE it
  /// publishes the look, so video_render finds them ready. Returns at once when there is nothing to do. The caller may
  /// hold no lock that the graphics thread takes.
  void prepare(std::uint32_t width, std::uint32_t height, const core::VisualControls& look);

  struct Frame {
    gs_texture_t* from = nullptr; ///< Null: LIVE alone.
    gs_texture_t* live = nullptr;
    core::BlendWeights weights;   ///< `live` weighs `from` (the outgoing LIVE), `cue` weighs `live`.
    bool lumaWipe = false;
    float level = 1.0F;   ///< Colour, already premultiplied: core::pictureLevel().
    float opacity = 1.0F; ///< Alpha: core::pictureOpacity(). May be below `level` during a crossfade.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
  };

  /// `newFrame` is true on the first draw of an OBS frame: the look (and Trails' history) advances once for each
  /// frame however many times the source is drawn.
  void draw(const Frame& frame, const LookState& look, bool newFrame);

private:
  gs_texture_t* renderLook(const Frame& frame, const LookState& look);
  static void drawTake(const Frame& frame, float level, float opacity);

  // Written by prepare() inside the graphics context, so draw() may read them, and so may the worker without entering it.
  LookTargets have_;
  std::uint32_t width_ = 0; ///< The size of the off-screen targets. The last pass scales if the source's size moved on.
  std::uint32_t height_ = 0;

  gs_texrender_t* take_ = nullptr;
  std::array<gs_texrender_t*, 2> scratch_{};
  std::array<gs_texrender_t*, 2> glow_{};
  std::array<gs_texrender_t*, 2> history_{};
  int historyIndex_ = 0;
  bool historyValid_ = false;
  gs_texture_t* lookResult_ = nullptr; // owned by one of the targets above
};

} // namespace milkdobs::obs
