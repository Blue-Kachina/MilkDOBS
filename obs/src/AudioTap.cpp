// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AudioTap.h"

#include <util/platform.h>

#include <algorithm>
#include <cstdlib>

namespace milkdobs::obs {

namespace {
constexpr std::uint32_t kScratchFrames = 4096; // OBS packets are 1024 frames (AUDIO_OUTPUT_FRAMES); chunked if larger
}

AudioTap::AudioTap(core::AudioRing& ring) : ring_(ring), scratch_(static_cast<std::size_t>(kScratchFrames) * 2) {
  audio_t* audio = obs_get_audio();
  if (audio != nullptr) {
    channels_ = static_cast<int>(audio_output_get_channels(audio));
  }
}

AudioTap::~AudioTap() { detach(); }

void AudioTap::attachSource(obs_source_t* source) {
  const std::lock_guard lock(controlMutex_);
  detachLocked();
  if (source == nullptr) {
    return;
  }
  weak_ = obs_source_get_weak_source(source);
  key_ = obs_source_get_uuid(source);
  haveAdjust_ = false; // no callback is registered here (detachLocked waited out the last one)
  obs_source_add_audio_capture_callback(source, &AudioTap::onCapture, this);
}

void AudioTap::attachMix(int mix) {
  const std::lock_guard lock(controlMutex_);
  detachLocked();
  if (mix < 1 || mix > 6) {
    return;
  }
  audio_convert_info conversion{};
  conversion.samples_per_sec = audio_output_get_sample_rate(obs_get_audio());
  conversion.format = AUDIO_FORMAT_FLOAT_PLANAR;
  conversion.speakers = SPEAKERS_STEREO;
  mix_ = mix;
  key_ = "mix:" + std::to_string(mix);
  haveAdjust_ = false;
  obs_add_raw_audio_callback(static_cast<size_t>(mix - 1), &conversion, &AudioTap::onRawMix, this);
}

void AudioTap::detach() {
  const std::lock_guard lock(controlMutex_);
  detachLocked();
}

void AudioTap::detachLocked() {
  if (weak_ != nullptr) {
    obs_source_t* source = obs_weak_source_get_source(weak_);
    if (source != nullptr) {
      obs_source_remove_audio_capture_callback(source, &AudioTap::onCapture, this);
      obs_source_release(source);
    }
    // If the source is already gone its callback list went with it: nothing can call us any more.
    obs_weak_source_release(weak_);
    weak_ = nullptr;
  }
  if (mix_ != 0) {
    obs_remove_raw_audio_callback(static_cast<size_t>(mix_ - 1), &AudioTap::onRawMix, this);
    mix_ = 0;
  }
  key_.clear();
}

bool AudioTap::attached() const {
  const std::lock_guard lock(controlMutex_);
  return weak_ != nullptr || mix_ != 0;
}

bool AudioTap::attachedAlive() const {
  const std::lock_guard lock(controlMutex_);
  if (mix_ != 0) {
    return true;
  }
  if (weak_ == nullptr) {
    return false;
  }
  obs_source_t* source = obs_weak_source_get_source(weak_);
  if (source == nullptr) {
    return false;
  }
  const bool alive = !obs_source_removed(source);
  obs_source_release(source);
  return alive;
}

std::string AudioTap::attachedKey() const {
  const std::lock_guard lock(controlMutex_);
  return key_;
}

void AudioTap::onCapture(void* param, obs_source_t*, const struct audio_data* audio, bool muted) {
  auto* self = static_cast<AudioTap*>(param);
  const auto* planes = reinterpret_cast<const float* const*>(audio->data);
  self->write(planes, audio->frames, audio->timestamp, muted);
}

void AudioTap::onRawMix(void* param, size_t, struct audio_data* audio) {
  auto* self = static_cast<AudioTap*>(param);
  const auto* planes = reinterpret_cast<const float* const*>(audio->data);
  self->write(planes, audio->frames, audio->timestamp, false);
}

void AudioTap::write(const float* const* planes, std::uint32_t frames, std::uint64_t rawTimestamp, bool muted) noexcept {
  packets_.fetch_add(1, std::memory_order_relaxed);
  // libobs hands capture callbacks the packet's own timestamp, before it applies the source's timing adjustment
  // (obs-source.c source_output_audio_data signals `data`, not the adjusted `in`; checked in 31.1.1). An async
  // media source then runs on its own clock, seconds or more away from OBS video time (measured in 33.0.3). Do
  // what libobs does: trust a timestamp within 2 s of now, otherwise re-base it onto now and keep that offset.
  const auto now = static_cast<std::int64_t>(os_gettime_ns());
  const auto raw = static_cast<std::int64_t>(rawTimestamp);
  constexpr std::int64_t kMaxDrift = 2'000'000'000;
  if (!haveAdjust_ || std::llabs(raw + timingAdjust_ - now) > kMaxDrift) {
    timingAdjust_ = std::llabs(raw - now) > kMaxDrift ? now - raw : 0;
    haveAdjust_ = true;
    timingResets_.fetch_add(1, std::memory_order_relaxed);
  }
  const auto timestamp = static_cast<std::uint64_t>(raw + timingAdjust_);
  const float gain = gain_.load(std::memory_order_relaxed);
  const bool silence = muted && !ignoreMute_.load(std::memory_order_relaxed);
  const float* left = planes[0];
  const float* right = (channels_ >= 2 && planes[1] != nullptr) ? planes[1] : planes[0]; // mono is duplicated
  const std::uint32_t rate = audio_output_get_sample_rate(obs_get_audio());
  std::uint32_t done = 0;
  while (done < frames) {
    const std::uint32_t n = std::min(frames - done, kScratchFrames);
    float* out = scratch_.data();
    for (std::uint32_t i = 0; i < n; ++i) {
      const float l = (silence || left == nullptr) ? 0.0F : left[done + i] * gain;
      const float r = (silence || right == nullptr) ? 0.0F : right[done + i] * gain;
      out[i * 2] = l;
      out[i * 2 + 1] = r;
    }
    // Timestamps continue through silence so timing stays mapped (docs/08).
    const std::uint64_t chunkTs = timestamp + static_cast<std::uint64_t>(done) * 1'000'000'000ULL / (rate == 0 ? 48000 : rate);
    ring_.writeStamped(out, n, static_cast<std::int64_t>(chunkTs));
    done += n;
  }
}

} // namespace milkdobs::obs
