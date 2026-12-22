// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Ported from MilkDAWp2 core/src/AudioRing.cpp@9941b15

#include "milkdobs/core/AudioRing.h"

#include <algorithm>
#include <cassert>

namespace milkdobs::core {

namespace {

void storeFloats(std::atomic<float>* dest, const float* src, std::size_t count) noexcept {
  for (std::size_t i = 0; i < count; ++i) {
    dest[i].store(src[i], std::memory_order_relaxed);
  }
}

void loadFloats(float* dest, const std::atomic<float>* src, std::size_t count) noexcept {
  for (std::size_t i = 0; i < count; ++i) {
    dest[i] = src[i].load(std::memory_order_relaxed);
  }
}

} // namespace

AudioRing::AudioRing(std::size_t capacityFrames, int numChannels, std::uint32_t sampleRateHz,
                     std::size_t indexPackets, std::int64_t gapToleranceNs)
    : capacityFrames_(capacityFrames), numChannels_(numChannels),
      buffer_(capacityFrames * static_cast<std::size_t>(numChannels)), // value-initialized to 0.0f (C++20)
      sampleRateHz_(sampleRateHz == 0 ? 48000 : sampleRateHz), gapToleranceNs_(gapToleranceNs),
      slots_(indexPackets == 0 ? 1 : indexPackets) {
  assert(capacityFrames_ > 0);
  assert(numChannels_ > 0);
}

std::int64_t AudioRing::packetEndNs(const Packet& packet) const noexcept {
  return packet.timestampNs +
         static_cast<std::int64_t>(static_cast<std::uint64_t>(packet.frames) * 1'000'000'000ULL / sampleRateHz_);
}

void AudioRing::writeStamped(const float* interleaved, std::size_t numFrames, std::int64_t timestampNs) noexcept {
  const std::uint64_t startFrame = writePosition_.load(std::memory_order_relaxed);

  std::uint32_t flags = 0;
  if (havePrevious_) {
    const std::int64_t delta = timestampNs - expectedNextNs_;
    if (delta < -gapToleranceNs_) {
      flags = kResetBefore;
      resets_.fetch_add(1, std::memory_order_relaxed);
    } else if (delta > gapToleranceNs_ || unstampedWrite_) {
      flags = kGapBefore;
      gaps_.fetch_add(1, std::memory_order_relaxed);
    }
  }

  write(interleaved, numFrames);
  unstampedWrite_ = false;
  havePrevious_ = true;
  const auto frames32 = static_cast<std::uint32_t>(std::min<std::size_t>(numFrames, 0xFFFFFFFFu));
  expectedNextNs_ =
      timestampNs + static_cast<std::int64_t>(static_cast<std::uint64_t>(frames32) * 1'000'000'000ULL / sampleRateHz_);

  const std::uint64_t number = packetCount_.load(std::memory_order_relaxed);
  Slot& slot = slots_[static_cast<std::size_t>(number % slots_.size())];
  slot.seq.store(2 * number + 1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  slot.startFrame.store(startFrame, std::memory_order_relaxed);
  slot.timestampNs.store(timestampNs, std::memory_order_relaxed);
  slot.framesAndFlags.store((static_cast<std::uint64_t>(flags) << 32) | frames32, std::memory_order_relaxed);
  slot.seq.store(2 * (number + 1), std::memory_order_release);
  packetCount_.store(number + 1, std::memory_order_release);
}

bool AudioRing::loadPacket(std::uint64_t number, Packet& out) const noexcept {
  const Slot& slot = slots_[static_cast<std::size_t>(number % slots_.size())];
  const std::uint64_t expected = 2 * (number + 1);
  if (slot.seq.load(std::memory_order_acquire) != expected) {
    return false; // overwritten by a newer packet, or mid-write
  }
  out.startFrame = slot.startFrame.load(std::memory_order_relaxed);
  out.timestampNs = slot.timestampNs.load(std::memory_order_relaxed);
  const std::uint64_t packed = slot.framesAndFlags.load(std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_acquire);
  if (slot.seq.load(std::memory_order_relaxed) != expected) {
    return false; // torn
  }
  out.frames = static_cast<std::uint32_t>(packed & 0xFFFFFFFFu);
  out.flags = static_cast<std::uint32_t>(packed >> 32);
  return true;
}

AudioRing::TimeMapping AudioRing::frameAtTime(std::int64_t timestampNs) const noexcept {
  TimeMapping result;
  const std::uint64_t count = packetCount_.load(std::memory_order_acquire);
  if (count == 0) {
    return result; // NoData
  }
  const std::uint64_t oldest = count > slots_.size() ? count - slots_.size() : 0;
  const std::uint64_t writePos = writePosition_.load(std::memory_order_acquire);
  const auto finish = [&](MapStatus status, std::uint64_t frame, const Packet& p) {
    result.status = status;
    result.frame = frame;
    result.packetStart = p.startFrame;
    result.packetFrames = p.frames;
    const bool gone = writePos > frame && (writePos - frame) > capacityFrames_;
    if (gone && (status == MapStatus::Exact || status == MapStatus::InGap || status == MapStatus::Early)) {
      result.status = MapStatus::Evicted;
    }
    return result;
  };

  Packet packet;
  Packet last; // the oldest packet successfully read so far
  bool haveLast = false;
  for (std::uint64_t n = count; n-- > oldest;) {
    if (!loadPacket(n, packet)) {
      break; // the writer lapped us; what is left is "older than remembered"
    }
    const std::int64_t end = packetEndNs(packet);
    if (n == count - 1 && timestampNs >= end) {
      return finish(MapStatus::Late, packet.startFrame + packet.frames, packet);
    }
    if (packet.timestampNs <= timestampNs) {
      if (timestampNs < end) {
        const auto elapsed = static_cast<std::uint64_t>(timestampNs - packet.timestampNs);
        std::uint64_t offset = elapsed * sampleRateHz_ / 1'000'000'000ULL;
        if (offset >= packet.frames) {
          offset = packet.frames > 0 ? packet.frames - 1 : 0;
        }
        return finish(MapStatus::Exact, packet.startFrame + offset, packet);
      }
      // After this packet's end and before the next one's start: either a
      // sliver inside the jitter tolerance (the next packet follows on) or a
      // real gap. Both resume at the same frame; never interpolate across it.
      const bool gap = haveLast && (last.flags & kGapBefore) != 0;
      return finish(gap ? MapStatus::InGap : MapStatus::Exact, packet.startFrame + packet.frames, packet);
    }
    if ((packet.flags & kResetBefore) != 0) {
      return finish(MapStatus::Discontinuous, packet.startFrame, packet); // time ran backwards here
    }
    last = packet;
    haveLast = true;
  }
  if (!haveLast) {
    return result; // nothing readable
  }
  return finish(MapStatus::Early, last.startFrame, last);
}

bool AudioRing::timeAtFrame(std::uint64_t frame, std::int64_t& timestampNsOut) const noexcept {
  const std::uint64_t count = packetCount_.load(std::memory_order_acquire);
  const std::uint64_t oldest = count > slots_.size() ? count - slots_.size() : 0;
  Packet packet;
  for (std::uint64_t n = count; n-- > oldest;) {
    if (!loadPacket(n, packet)) {
      return false;
    }
    if (packet.startFrame <= frame) {
      if (frame >= packet.startFrame + packet.frames) {
        return false; // between packets: written without a stamp
      }
      timestampNsOut = packet.timestampNs + static_cast<std::int64_t>((frame - packet.startFrame) * 1'000'000'000ULL /
                                                                      sampleRateHz_);
      return true;
    }
  }
  return false;
}

void AudioRing::write(const float* interleaved, std::size_t numFrames) noexcept {
  unstampedWrite_ = true; // writeStamped() clears it again after its own write
  const std::size_t channels = static_cast<std::size_t>(numChannels_);
  const std::uint64_t writePosBefore = writePosition_.load(std::memory_order_relaxed);

  std::size_t framesToStore = numFrames;
  const float* src = interleaved;
  if (framesToStore > capacityFrames_) {
    // Only the most recent capacityFrames_ frames can survive; the rest are
    // dropped (the reader could never have kept up with them anyway).
    const std::size_t skip = framesToStore - capacityFrames_;
    src += skip * channels;
    framesToStore = capacityFrames_;
  }

  const std::uint64_t startFrame = writePosBefore + (numFrames - framesToStore);
  const std::size_t startIndex = static_cast<std::size_t>(startFrame % capacityFrames_);

  // Seqlock-style: announce the frames about to be overwritten before
  // touching the buffer, so a reader that sees any new sample also sees
  // writeReserve_ covering it (the fences pair with copyFrames()'s).
  writeReserve_.store(writePosBefore + numFrames, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);

  const std::size_t firstChunk = std::min(framesToStore, capacityFrames_ - startIndex);
  storeFloats(&buffer_[startIndex * channels], src, firstChunk * channels);

  if (firstChunk < framesToStore) {
    const std::size_t remaining = framesToStore - firstChunk;
    storeFloats(&buffer_[0], src + firstChunk * channels, remaining * channels);
  }

  // Publish the data before advancing the cursor a reader synchronizes on.
  writePosition_.store(writePosBefore + numFrames, std::memory_order_release);
}

void AudioRing::copyFrames(float* dest, std::int64_t fromFrame, std::size_t numFrames) const noexcept {
  const std::uint64_t writePos = writePosition_.load(std::memory_order_acquire);
  const std::size_t channels = static_cast<std::size_t>(numChannels_);

  for (std::size_t i = 0; i < numFrames; ++i) {
    const std::int64_t frame = fromFrame + static_cast<std::int64_t>(i);
    const bool available = frame >= 0 && static_cast<std::uint64_t>(frame) < writePos &&
                            (writePos - static_cast<std::uint64_t>(frame)) <= capacityFrames_;
    if (!available) {
      std::fill_n(dest + i * channels, channels, 0.0f);
      continue;
    }
    const std::size_t index = static_cast<std::size_t>(static_cast<std::uint64_t>(frame) % capacityFrames_);
    loadFloats(dest + i * channels, &buffer_[index * channels], channels);
  }

  // A write() that overlapped the copy may have replaced some of those frames
  // with newer audio. Anything it could have reached is zeroed, as the
  // "already overwritten" frames are.
  std::atomic_thread_fence(std::memory_order_acquire);
  const std::uint64_t reserve = writeReserve_.load(std::memory_order_relaxed);
  if (reserve == writePos) {
    return;
  }
  for (std::size_t i = 0; i < numFrames; ++i) {
    const std::int64_t frame = fromFrame + static_cast<std::int64_t>(i);
    if (frame >= 0 && (reserve - static_cast<std::uint64_t>(frame)) > capacityFrames_) {
      std::fill_n(dest + i * channels, channels, 0.0f);
    }
  }
}

void AudioRing::copyLatest(float* dest, std::size_t numFrames) const noexcept {
  const std::uint64_t writePos = writePosition_.load(std::memory_order_acquire);
  const std::int64_t fromFrame = static_cast<std::int64_t>(writePos) - static_cast<std::int64_t>(numFrames);
  copyFrames(dest, fromFrame, numFrames);
}

bool AudioRing::consumeHop(float* dest, std::size_t numFrames) noexcept {
  const std::uint64_t writePos = writePosition_.load(std::memory_order_acquire);

  // If the reader fell behind by more than the ring holds, the frames in
  // between are unrecoverable; snap forward to the oldest one still buffered.
  if (writePos > readPosition_ && (writePos - readPosition_) > capacityFrames_) {
    readPosition_ = writePos - capacityFrames_;
  }

  if (writePos < readPosition_ + numFrames) {
    return false;
  }

  copyFrames(dest, static_cast<std::int64_t>(readPosition_), numFrames);
  readPosition_ += numFrames;
  return true;
}

} // namespace milkdobs::core
