// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An OBS source as a preset texture (docs/09 "OBS sources as preset textures"): the strip's `texture_source_uuid`, which a
// preset samples as `sampler_camera`, `sampler_video` or `sampler_subject`.
//
// Once per video frame, and only while a deck that renders samples it: the picture staged in the previous frame is copied
// into that deck's input mailbox, then the source is drawn again and staged. One frame of latency.

#pragma once

#include <obs-module.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "milkdobs/engine/Deck.h"

namespace milkdobs::obs {

class TextureInput {
public:
  explicit TextureInput(obs_source_t* parent) : parent_(parent) {}
  ~TextureInput() = default; // release() first
  TextureInput(const TextureInput&) = delete;
  TextureInput& operator=(const TextureInput&) = delete;

  // ---- the strip's worker ----

  /// Follows the setting: finds the source (again), makes it an active child of the strip, and lets go of one that was
  /// removed. "" is None. Call it about once a second; it does nothing while all is well.
  void maintain(const std::string& uuid);
  /// Lets go of the source. After the worker has stopped, any thread; frees the GPU objects too.
  void release();

  // ---- any thread ----

  /// obs_source_info::enum_active_sources.
  void enumActive(obs_source_enum_proc_t callback, void* param);
  [[nodiscard]] std::uint64_t captures() const noexcept { return captures_.load(std::memory_order_relaxed); }
  [[nodiscard]] bool bound() const noexcept { return bound_.load(std::memory_order_relaxed); }

  // ---- OBS graphics thread: no waiting, no allocation ----

  /// Hands the staged picture to the decks in `wanted` (null: that deck does not need one). They must stay alive during the
  /// call. Black, once, when there is no source any more.
  void deliver(const std::array<engine::Deck*, 2>& wanted) noexcept;
  /// Draws the source, cropped to the strip's shape, and stages it for the next deliver(). Not while decks are held: other
  /// sources render in here.
  void capture(std::uint32_t stripWidth, std::uint32_t stripHeight);
  /// Nobody samples the texture: a picture still staged would be old by the time somebody does.
  void idle() noexcept { staged_ = -1; }

private:
  [[nodiscard]] obs_source_t* strongSource(); ///< Release it. Null while there is none.
  [[nodiscard]] bool makeGpuObjects();
  void drop();

  obs_source_t* parent_;

  std::mutex mutex_; ///< Guards weak_, for as long as it takes to copy a pointer. The render path only tries it.
  obs_weak_source_t* weak_ = nullptr;
  std::string key_;     // worker
  std::string refused_; // worker: logged once
  std::atomic<bool> bound_{false};
  std::atomic<bool> visualizer_{false}; ///< The source is another MilkDOBS.
  std::atomic<std::uint64_t> captures_{0};

  // Made by the worker inside the graphics context, before bound_ is first true.
  gs_texrender_t* target_ = nullptr;
  std::array<gs_stagesurf_t*, 2> stage_{nullptr, nullptr};

  // graphics thread only
  int staged_ = -1; ///< Which surface holds the previous frame's picture; -1: none.
  int next_ = 0;
  bool capturing_ = false;
  std::array<engine::Deck*, 2> showsPicture_{nullptr, nullptr}; ///< Compared, never followed: the deck may be gone.
};

} // namespace milkdobs::obs
