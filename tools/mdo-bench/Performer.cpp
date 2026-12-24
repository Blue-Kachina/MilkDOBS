// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A drawn person dancing before a camera, for presets that sample the texture input: no camera, no file, and every run is
// the same. In a room (opaque, so core::SubjectMatte has to find them) or cut out, as a background-removal filter gives.

#include <algorithm>
#include <cmath>

#include "Common.h"

namespace bench {

namespace {
struct V2 {
  float x = 0, y = 0;
};
struct Colour {
  float r = 0, g = 0, b = 0;
};
float capsule(V2 p, V2 a, V2 b, float radius) {
  const V2 pa{p.x - a.x, p.y - a.y};
  const V2 ba{b.x - a.x, b.y - a.y};
  const float h = std::clamp((pa.x * ba.x + pa.y * ba.y) / (ba.x * ba.x + ba.y * ba.y), 0.0F, 1.0F);
  return std::hypot(pa.x - ba.x * h, pa.y - ba.y * h) - radius;
}
float ellipse(V2 p, V2 c, float rx, float ry) {
  return (std::hypot((p.x - c.x) / rx, (p.y - c.y) / ry) - 1.0F) * std::min(rx, ry);
}
} // namespace

void drawPerformer(std::vector<std::uint8_t>& rgba, int size, double seconds, bool cutOut) {
  rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
  const float t = static_cast<float>(seconds) * 6.2831853F * 124.0F / 60.0F; // a turn a beat
  const float sway = 0.07F * std::sin(t * 0.5F);
  const float bob = 0.02F * std::cos(t);
  const V2 head{0.5F + sway * 1.3F, 0.32F + bob};
  const V2 chest{0.5F + sway * 0.8F, 0.72F + bob * 0.5F};
  const V2 shoulderL{chest.x - 0.19F, chest.y - 0.10F};
  const V2 shoulderR{chest.x + 0.19F, chest.y - 0.10F};
  const V2 elbowL{shoulderL.x - 0.17F, shoulderL.y + 0.05F + 0.12F * std::sin(t * 0.25F)};
  const V2 elbowR{shoulderR.x + 0.17F, shoulderR.y + 0.05F - 0.12F * std::sin(t * 0.25F)};
  const V2 handL{elbowL.x - 0.04F + 0.08F * std::sin(t * 0.5F), elbowL.y - 0.24F};
  const V2 handR{elbowR.x + 0.04F + 0.08F * std::sin(t * 0.5F), elbowR.y - 0.24F};
  const float pixel = 1.0F / static_cast<float>(size);
  std::uint8_t* out = rgba.data();
  for (int row = 0; row < size; ++row) {
    for (int col = 0; col < size; ++col, out += 4) {
      const float u = (static_cast<float>(col) + 0.5F) * pixel;
      const V2 p{(u - 0.5F) * 16.0F / 9.0F + 0.5F, (static_cast<float>(row) + 0.5F) * pixel}; // square units
      Colour c;
      if (!cutOut) { // a lit wall with a picture on it and a sideboard
        const float wall = 0.62F - 0.13F * u - 0.06F * p.y;
        c = {wall, wall * 0.97F, wall * 0.9F};
        if (u > 0.80F && u < 0.93F && p.y > 0.12F && p.y < 0.34F) {
          c = {0.35F, 0.42F, 0.40F};
        }
        if (u < 0.17F && p.y > 0.72F) {
          c = {0.36F, 0.25F, 0.17F};
        }
      }
      float cover = 0.0F;
      const auto draw = [&](float distance, Colour with) {
        const float a = std::clamp(0.5F - distance / (2.0F * pixel), 0.0F, 1.0F);
        const float light = 0.82F + 0.35F * std::clamp(-distance * 9.0F, 0.0F, 1.0F) - 0.25F * (p.x - 0.5F);
        c = {c.r + (with.r * light - c.r) * a, c.g + (with.g * light - c.g) * a, c.b + (with.b * light - c.b) * a};
        cover = std::max(cover, a);
      };
      const Colour skin{0.80F, 0.56F, 0.44F};
      const Colour shirt = std::fmod(p.y - chest.y + 2.0F, 0.09F) < 0.025F ? Colour{0.85F, 0.82F, 0.72F} : Colour{0.72F, 0.12F, 0.20F};
      const Colour hair{0.13F, 0.08F, 0.07F};
      draw(ellipse(p, {head.x, head.y - 0.03F}, 0.125F, 0.155F), hair);
      draw(capsule(p, {head.x, head.y + 0.1F}, {chest.x, chest.y - 0.1F}, 0.05F), skin);
      draw(capsule(p, {chest.x - 0.10F, chest.y}, {chest.x + 0.10F, chest.y}, 0.15F), shirt);
      draw(capsule(p, {chest.x, chest.y + 0.02F}, {chest.x, 1.3F}, 0.21F), shirt);
      draw(capsule(p, shoulderL, elbowL, 0.055F), shirt);
      draw(capsule(p, shoulderR, elbowR, 0.055F), shirt);
      draw(capsule(p, elbowL, handL, 0.04F), skin);
      draw(capsule(p, elbowR, handR, 0.04F), skin);
      draw(ellipse(p, handL, 0.05F, 0.06F), skin);
      draw(ellipse(p, handR, 0.05F, 0.06F), skin);
      draw(ellipse(p, {head.x, head.y + 0.02F}, 0.10F, 0.13F), skin);
      draw(ellipse(p, {head.x - 0.04F, head.y}, 0.017F, 0.012F), {0.05F, 0.05F, 0.08F});
      draw(ellipse(p, {head.x + 0.04F, head.y}, 0.017F, 0.012F), {0.05F, 0.05F, 0.08F});
      draw(ellipse(p, {head.x, head.y + 0.08F}, 0.04F, 0.010F + 0.012F * (1.0F + std::sin(t))), {0.45F, 0.08F, 0.10F});
      // The camera's grain, the same in every run.
      const auto grain = static_cast<float>((col * 7919 + row * 104729 + static_cast<int>(seconds * 60.0) * 31) % 7 - 3);
      const auto byte = [&](float v) { return static_cast<std::uint8_t>(std::clamp(v * 255.0F + grain * cover, 0.0F, 255.0F)); };
      const auto roomByte = [&](float v) { return static_cast<std::uint8_t>(std::clamp(v * 255.0F + grain, 0.0F, 255.0F)); };
      out[0] = cutOut ? byte(c.r) : roomByte(c.r);
      out[1] = cutOut ? byte(c.g) : roomByte(c.g);
      out[2] = cutOut ? byte(c.b) : roomByte(c.b);
      out[3] = cutOut ? static_cast<std::uint8_t>(cover * 255.0F + 0.5F) : std::uint8_t{255};
    }
  }
}

} // namespace bench
