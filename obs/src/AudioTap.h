// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <obs.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "milkdobs/core/AudioRing.h"

namespace milkdobs::obs {

/// Copies one OBS audio input into a source's AudioRing (docs/08 "The AudioTap").
///
/// - The capture callback only converts planar float into a preallocated interleaved scratch buffer, applies
///   gain and mute, and writes the ring with the packet's timestamp: no lock, no allocation, no logging.
/// - Only one input is attached at a time, so the ring keeps a single writer. attach/detach are for the
///   UI or worker threads and never run on the audio or graphics thread.
/// - Removing a callback (obs_source_remove_audio_capture_callback / obs_remove_raw_audio_callback) waits for
///   a running call to finish, so after detach() no callback runs and none will.
class AudioTap {
public:
  explicit AudioTap(core::AudioRing& ring);
  ~AudioTap();
  AudioTap(const AudioTap&) = delete;
  AudioTap& operator=(const AudioTap&) = delete;

  /// Attaches to `source` (a strong reference the caller keeps ownership of). Replaces any earlier input.
  void attachSource(obs_source_t* source);
  /// Attaches to mix track `mix` (1-6), the whole stream mix after volume.
  void attachMix(int mix);
  void detach();

  /// Whether the attached source still exists and has not been removed. False when nothing is attached.
  [[nodiscard]] bool attachedAlive() const;
  [[nodiscard]] bool attached() const;
  /// What is attached: a source UUID, "mix:N", or "".
  [[nodiscard]] std::string attachedKey() const;

  void setGain(float linear) noexcept { gain_.store(linear, std::memory_order_relaxed); }
  void setIgnoreMute(bool ignore) noexcept { ignoreMute_.store(ignore, std::memory_order_relaxed); }
  [[nodiscard]] std::uint64_t packets() const noexcept { return packets_.load(std::memory_order_relaxed); }
  /// How often the packet clock was (re)based onto OBS time (see write()).
  [[nodiscard]] std::uint64_t timingResets() const noexcept { return timingResets_.load(std::memory_order_relaxed); }

private:
  static void onCapture(void* param, obs_source_t* source, const struct audio_data* audio, bool muted);
  static void onRawMix(void* param, size_t mix, struct audio_data* audio);
  void write(const float* const* planes, std::uint32_t frames, std::uint64_t timestamp, bool muted) noexcept;
  void detachLocked();

  core::AudioRing& ring_;
  mutable std::mutex controlMutex_; // attach/detach only; never taken by a callback
  obs_weak_source_t* weak_ = nullptr;
  std::string key_;
  int mix_ = 0;
  int channels_ = 2;
  std::vector<float> scratch_; // interleaved stereo, preallocated
  std::atomic<float> gain_{1.0F};
  std::atomic<bool> ignoreMute_{true};
  std::atomic<std::uint64_t> packets_{0};
  std::atomic<std::uint64_t> timingResets_{0};
  // Writer (callback) state. A new input starts over: attach*() reset it before the callback is added.
  bool haveAdjust_ = false;
  std::int64_t timingAdjust_ = 0;
};

} // namespace milkdobs::obs
