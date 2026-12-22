// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The look pass order and constants follow MilkDAWp2 engine/src/EffectsChain.cpp@9941b15.

#include "Compositor.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace milkdobs::obs {

namespace {

constexpr float kMaxTrailsDecay = 0.96F;

struct Effects {
  gs_effect_t* compose = nullptr;
  gs_effect_t* look = nullptr;
  gs_eparam_t* from = nullptr;
  gs_eparam_t* live = nullptr;
  gs_eparam_t* wFrom = nullptr;
  gs_eparam_t* wLive = nullptr;
  gs_eparam_t* bloom = nullptr;
  gs_eparam_t* wipe = nullptr;
  gs_eparam_t* zoomFrom = nullptr;
  gs_eparam_t* zoomLive = nullptr;
  gs_eparam_t* split = nullptr;
  gs_eparam_t* level = nullptr;
  gs_eparam_t* opacity = nullptr;
  gs_eparam_t* image = nullptr;
  gs_eparam_t* second = nullptr;
  gs_eparam_t* size = nullptr;
  gs_eparam_t* hue = nullptr;
  gs_eparam_t* saturation = nullptr;
  gs_eparam_t* brightness = nullptr;
  gs_eparam_t* zoom = nullptr;
  gs_eparam_t* angle = nullptr;
  gs_eparam_t* pixelate = nullptr;
  gs_eparam_t* lookSplit = nullptr;
  gs_eparam_t* mirror = nullptr;
  gs_eparam_t* segments = nullptr;
  gs_eparam_t* stepUv = nullptr;
  gs_eparam_t* amount = nullptr;
};
Effects gFx; // written at module load and unload, read by the graphics thread in between

gs_effect_t* loadEffect(const char* file) {
  char* path = obs_module_file(file);
  if (path == nullptr) {
    blog(LOG_ERROR, "[milkdobs] %s is missing from the module's data folder", file);
    return nullptr;
  }
  char* errors = nullptr;
  gs_effect_t* effect = gs_effect_create_from_file(path, &errors);
  if (effect == nullptr) {
    blog(LOG_ERROR, "[milkdobs] %s failed to compile: %s", file, errors != nullptr ? errors : "?");
  }
  bfree(errors);
  bfree(path);
  return effect;
}

/// Runs `body` with `target` bound at w x h, blending off, and returns its texture (null if it could not be made).
template <typename Body>
gs_texture_t* into(gs_texrender_t* target, std::uint32_t w, std::uint32_t h, Body&& body) {
  gs_texrender_reset(target);
  if (!gs_texrender_begin(target, w, h)) {
    return nullptr;
  }
  gs_ortho(0.0F, static_cast<float>(w), 0.0F, static_cast<float>(h), -100.0F, 100.0F);
  body();
  gs_texrender_end(target);
  return gs_texrender_get_texture(target);
}

/// Gives `target` its texture now, so that a later into() at the same size creates nothing.
bool makeTarget(gs_texrender_t* target, std::uint32_t w, std::uint32_t h) {
  gs_texrender_reset(target);
  if (!gs_texrender_begin(target, w, h)) {
    return false;
  }
  gs_texrender_end(target);
  return true;
}

constexpr std::uint32_t glowSize(std::uint32_t size) { return std::max(size / 4, 1U); }

void pass(const char* technique, gs_texture_t* source, std::uint32_t w, std::uint32_t h) {
  gs_effect_set_texture(gFx.image, source);
  while (gs_effect_loop(gFx.look, technique)) {
    gs_draw_sprite(source, 0, w, h);
  }
}

void setVec2(gs_eparam_t* param, float x, float y) {
  vec2 v{};
  vec2_set(&v, x, y);
  gs_effect_set_vec2(param, &v);
}

} // namespace

void loadEffects() {
  obs_enter_graphics();
  gFx.compose = loadEffect("effects/milkdobs_compose.effect");
  gFx.look = loadEffect("effects/milkdobs_look.effect");
  if (gFx.compose != nullptr) {
    const auto p = [](const char* name) { return gs_effect_get_param_by_name(gFx.compose, name); };
    gFx.from = p("image");
    gFx.live = p("image_b");
    gFx.wFrom = p("w_from");
    gFx.wLive = p("w_live");
    gFx.bloom = p("bloom");
    gFx.wipe = p("wipe");
    gFx.zoomFrom = p("zoom_from");
    gFx.zoomLive = p("zoom_live");
    gFx.split = p("rgb_split");
    gFx.level = p("level");
    gFx.opacity = p("opacity");
  }
  if (gFx.look != nullptr) {
    const auto p = [](const char* name) { return gs_effect_get_param_by_name(gFx.look, name); };
    gFx.image = p("image");
    gFx.second = p("second");
    gFx.size = p("size");
    gFx.hue = p("hue");
    gFx.saturation = p("saturation");
    gFx.brightness = p("brightness");
    gFx.zoom = p("zoom");
    gFx.angle = p("angle");
    gFx.pixelate = p("pixelate");
    gFx.lookSplit = p("rgb_split");
    gFx.mirror = p("mirror");
    gFx.segments = p("segments");
    gFx.stepUv = p("step_uv");
    gFx.amount = p("amount");
  }
  obs_leave_graphics();
}

void freeEffects() {
  obs_enter_graphics();
  gs_effect_destroy(gFx.compose);
  gs_effect_destroy(gFx.look);
  obs_leave_graphics();
  gFx = {};
}

bool effectsReady() noexcept { return gFx.compose != nullptr; }

Compositor::Compositor() {
  obs_enter_graphics();
  take_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE); // a small struct; prepare() makes its texture
  for (auto* set : {&scratch_, &glow_, &history_}) {
    for (auto& target : *set) {
      target = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    }
  }
  obs_leave_graphics();
}

Compositor::~Compositor() {
  obs_enter_graphics();
  gs_texrender_destroy(take_);
  for (auto* set : {&scratch_, &glow_, &history_}) {
    for (auto* target : *set) {
      gs_texrender_destroy(target);
    }
  }
  obs_leave_graphics();
}

void Compositor::prepare(std::uint32_t width, std::uint32_t height, const core::VisualControls& look) {
  const LookTargets need = lookTargetsFor(look, have_);
  if (need == LookTargets{} || (need == have_ && width == width_ && height == height_)) {
    return;
  }
  obs_enter_graphics();
  if (width != width_ || height != height_) {
    have_ = {}; // every group is remade at the new size
    width_ = width;
    height_ = height;
    historyValid_ = false;
    lookResult_ = nullptr;
  }
  // A group that could not be made stays off: its effect is skipped, and the next settings change tries again.
  if (need.base && !have_.base) {
    have_.base = makeTarget(take_, width, height) && makeTarget(scratch_[0], width, height) &&
                 makeTarget(scratch_[1], width, height);
  }
  if (need.glow && !have_.glow) {
    have_.glow = makeTarget(glow_[0], glowSize(width), glowSize(height)) &&
                 makeTarget(glow_[1], glowSize(width), glowSize(height));
  }
  if (need.trails && !have_.trails) {
    have_.trails = makeTarget(history_[0], width, height) && makeTarget(history_[1], width, height);
  }
  const bool complete = have_ == need;
  obs_leave_graphics();
  if (!complete) {
    blog(LOG_WARNING, "[milkdobs] could not make the look effects' textures at %ux%u", width, height);
  }
}

void Compositor::drawTake(const Frame& f, float level, float opacity) {
  gs_effect_set_float(gFx.level, level);
  gs_effect_set_float(gFx.opacity, opacity);
  gs_effect_set_texture_srgb(gFx.live, f.live);
  if (f.from == nullptr) {
    while (gs_effect_loop(gFx.compose, "Final")) {
      gs_draw_sprite(f.live, 0, f.width, f.height);
    }
    return;
  }
  gs_effect_set_texture_srgb(gFx.from, f.from);
  gs_effect_set_float(gFx.wFrom, f.weights.live);
  gs_effect_set_float(gFx.wLive, f.weights.cue);
  gs_effect_set_float(gFx.bloom, f.weights.bloom);
  gs_effect_set_float(gFx.wipe, f.lumaWipe ? f.weights.wipe : -1.0F);
  gs_effect_set_float(gFx.zoomFrom, f.weights.liveZoom);
  gs_effect_set_float(gFx.zoomLive, f.weights.cueZoom);
  gs_effect_set_float(gFx.split, f.weights.rgbSplit);
  while (gs_effect_loop(gFx.compose, "Draw")) {
    gs_draw_sprite(f.live, 0, f.width, f.height);
  }
}

gs_texture_t* Compositor::renderLook(const Frame& f, const LookState& look) {
  const core::VisualControls& c = look.controls();
  const auto fw = static_cast<float>(f.width);
  const auto fh = static_cast<float>(f.height);

  // The take, encoded to display values by the sRGB framebuffer; every later pass works on those.
  gs_enable_framebuffer_srgb(true);
  gs_texture_t* current = into(take_, f.width, f.height, [&] { drawTake(f, 1.0F, 1.0F); });
  gs_enable_framebuffer_srgb(false);
  if (current == nullptr) {
    return nullptr;
  }
  int next = 0;
  const auto stage = [&](auto&& body) {
    gs_texture_t* made = into(scratch_[static_cast<std::size_t>(next)], f.width, f.height, body);
    if (made != nullptr) {
      current = made;
      next = 1 - next;
    }
  };

  const bool geometryOrColour = c.hueDegrees != 0.0F || c.saturation != 1.0F || c.brightness != 1.0F || c.zoom != 0.0F ||
                                look.angle() != 0.0F || c.pixelate > 0.0F || c.mirror != core::MirrorMode::Off ||
                                c.kaleidoscopeSegments > 0 || c.rgbSplit > 0.0F;
  if (geometryOrColour) {
    setVec2(gFx.size, fw, fh);
    gs_effect_set_float(gFx.hue, c.hueDegrees * std::numbers::pi_v<float> / 180.0F);
    gs_effect_set_float(gFx.saturation, c.saturation);
    gs_effect_set_float(gFx.brightness, c.brightness);
    gs_effect_set_float(gFx.zoom, std::exp2(c.zoom));
    gs_effect_set_float(gFx.angle, look.angle());
    gs_effect_set_float(gFx.pixelate, 1.0F + c.pixelate * c.pixelate * fh / 16.0F);
    gs_effect_set_float(gFx.lookSplit, c.rgbSplit * 0.02F);
    gs_effect_set_float(gFx.mirror, static_cast<float>(static_cast<int>(c.mirror)));
    gs_effect_set_float(gFx.segments, static_cast<float>(c.kaleidoscopeSegments));
    stage([&] { pass("Main", current, f.width, f.height); });
  }
  if (c.blur > 0.0F) {
    const float spacing = c.blur * fh / 40.0F / 4.0F;
    setVec2(gFx.stepUv, spacing / fw, 0.0F);
    stage([&] { pass("Blur", current, f.width, f.height); });
    setVec2(gFx.stepUv, 0.0F, spacing / fh);
    stage([&] { pass("Blur", current, f.width, f.height); });
  }
  if (c.glow > 0.0F && have_.glow) {
    const std::uint32_t qw = glowSize(f.width);
    const std::uint32_t qh = glowSize(f.height);
    setVec2(gFx.stepUv, 1.0F / fw, 1.0F / fh);
    gs_texture_t* bright = into(glow_[0], qw, qh, [&] { pass("Bright", current, qw, qh); });
    const float spacing = static_cast<float>(qh) / 180.0F;
    if (bright != nullptr) {
      setVec2(gFx.stepUv, spacing / static_cast<float>(qw), 0.0F);
      gs_texture_t* across = into(glow_[1], qw, qh, [&] { pass("Blur", bright, qw, qh); });
      setVec2(gFx.stepUv, 0.0F, spacing / static_cast<float>(qh));
      bright = across != nullptr ? into(glow_[0], qw, qh, [&] { pass("Blur", across, qw, qh); }) : nullptr;
    }
    if (bright != nullptr) {
      gs_effect_set_float(gFx.amount, c.glow * 1.5F);
      gs_effect_set_texture(gFx.second, bright);
      stage([&] { pass("Glow", current, f.width, f.height); });
    }
  }
  if (c.trails > 0.0F && have_.trails) {
    gs_texture_t* previous =
        historyValid_ ? gs_texrender_get_texture(history_[static_cast<std::size_t>(historyIndex_)]) : nullptr;
    gs_effect_set_float(gFx.amount, previous != nullptr ? c.trails * kMaxTrailsDecay : 0.0F);
    gs_effect_set_texture(gFx.second, previous != nullptr ? previous : current);
    gs_texture_t* made = into(history_[static_cast<std::size_t>(1 - historyIndex_)], f.width, f.height,
                              [&] { pass("Trails", current, f.width, f.height); });
    if (made != nullptr) {
      current = made;
      historyIndex_ = 1 - historyIndex_;
      historyValid_ = true;
    }
  } else {
    historyValid_ = false;
  }
  return current;
}

void Compositor::draw(const Frame& f, const LookState& look, bool newFrame) {
  if (!effectsReady() || f.live == nullptr) {
    return;
  }
  const bool previousSrgb = gs_framebuffer_srgb_enabled();
  gs_blend_state_push();
  if (!look.active() || gFx.look == nullptr || !have_.base) {
    historyValid_ = false;
    lookResult_ = nullptr;
  } else if (newFrame || lookResult_ == nullptr) {
    gs_enable_blending(false);
    Frame offscreen = f;
    offscreen.width = width_; // not the source's size: after a resize that may be ahead of prepare() for some frames
    offscreen.height = height_;
    lookResult_ = renderLook(offscreen, look);
    gs_enable_blending(true);
  }
  gs_enable_framebuffer_srgb(true);
  gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
  if (lookResult_ != nullptr) {
    Frame result = f;
    result.from = nullptr;
    result.live = lookResult_;
    drawTake(result, f.level, f.opacity);
  } else {
    drawTake(f, f.level, f.opacity);
  }
  gs_blend_state_pop();
  gs_enable_framebuffer_srgb(previousSrgb);
}

} // namespace milkdobs::obs
