// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Ported from MilkDAWp2 core/include/milkdawp/core/AudioRing.h@9941b15

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace milkdobs::core {

/// Lock-free single-producer/single-consumer ring buffer for interleaved
/// float PCM (Phase 1.1, §4.2/§4.3). The audio thread is the sole writer
/// (write() never allocates or locks); the analysis thread is the sole
/// reader, pulling fixed-size hops via consumeHop(). copyLatest() is safe to
/// call from a third thread (e.g. a UI meter) since it only reads what's
/// already been published, but is *not* itself a second consumer: it does
/// not advance the hop-consumption cursor.
///
/// Capacity is in frames (samples per channel) and must be large enough to
/// cover the largest expected gap between audio callbacks and analysis hops;
/// write() overwrites the oldest unread frames if the analysis thread falls
/// behind (audio must never block on a full ring).
class AudioRing {
public:
  /// MilkDOBS addition (docs/08): the parallel timestamp index.
  /// `sampleRateHz` converts frames to nanoseconds; `indexPackets` is how many
  /// recent packets the index remembers (a power of two is not required);
  /// `gapToleranceNs` is how far a packet's timestamp may stray from the end of
  /// the previous packet before the stream is declared discontinuous.
  AudioRing(std::size_t capacityFrames, int numChannels, std::uint32_t sampleRateHz = 48000,
            std::size_t indexPackets = 4096, std::int64_t gapToleranceNs = 2'000'000);

  /// What a mapping query found. Never interpolates across a gap or reset.
  enum class MapStatus : std::uint8_t {
    Exact,         ///< Inside a packet: `frame` is that packet's start plus the elapsed frames.
    InGap,         ///< In the time between two packets that were not contiguous: `frame` is where audio resumes.
    Late,          ///< Newer than the newest packet: `frame` is the newest frame (the caller counts audio_late).
    Early,         ///< Older than the oldest remembered packet: `frame` is that packet's start.
    Evicted,       ///< Mapped, but the ring has already overwritten that frame.
    Discontinuous, ///< Time went backwards between here and the newest packet; no safe answer.
    NoData,        ///< Nothing stamped has been written.
  };
  struct TimeMapping {
    MapStatus status = MapStatus::NoData;
    std::uint64_t frame = 0;       ///< Absolute frame index (same numbering as samplePosition()).
    std::uint64_t packetStart = 0; ///< Start frame of the packet that answered.
    std::uint32_t packetFrames = 0;
  };

  /// Audio thread only. Same as write(), and records {first frame, count,
  /// `timestampNs`} in the index. `timestampNs` is the OBS clock time of the
  /// first frame. Never allocates or locks.
  void writeStamped(const float* interleaved, std::size_t numFrames, std::int64_t timestampNs) noexcept;

  /// Maps a time (OBS clock, ns) to an absolute frame index. Safe from any thread.
  [[nodiscard]] TimeMapping frameAtTime(std::int64_t timestampNs) const noexcept;

  /// Maps an absolute frame to the time (ns) it was stamped for, if its packet
  /// is still remembered. Safe from any thread.
  [[nodiscard]] bool timeAtFrame(std::uint64_t frame, std::int64_t& timestampNsOut) const noexcept;

  /// Counters since construction: stamped packets, forward gaps, backward resets.
  [[nodiscard]] std::uint64_t stampedPackets() const noexcept { return packetCount_.load(std::memory_order_acquire); }
  [[nodiscard]] std::uint64_t gapCount() const noexcept { return gaps_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::uint64_t resetCount() const noexcept { return resets_.load(std::memory_order_relaxed); }

  [[nodiscard]] std::size_t capacityFrames() const noexcept { return capacityFrames_; }
  [[nodiscard]] int numChannels() const noexcept { return numChannels_; }

  /// Absolute number of frames written since construction. Monotonic.
  [[nodiscard]] std::uint64_t samplePosition() const noexcept {
    return writePosition_.load(std::memory_order_acquire);
  }

  /// Audio thread only. Copies `numFrames` interleaved frames into the ring
  /// and advances the write cursor. Never allocates or locks.
  void write(const float* interleaved, std::size_t numFrames) noexcept;

  /// Copies the most recently written `numFrames` interleaved frames into
  /// `dest` (size numFrames * numChannels). Frames not yet written are left
  /// as zero. Safe to call concurrently with write(); does not affect
  /// consumeHop()'s cursor.
  void copyLatest(float* dest, std::size_t numFrames) const noexcept;

  /// Copies frames [fromFrame, fromFrame + numFrames) by absolute position
  /// (the same numbering as samplePosition()). Frames not written yet, or
  /// already overwritten, come back as zero. Safe to call concurrently with
  /// write(); does not affect consumeHop()'s cursor. This is what lets a
  /// second reader (the render thread feeding projectM, Phase 2.14) keep
  /// its own cursor and read exactly the frames it hasn't seen.
  void copyRange(float* dest, std::int64_t fromFrame, std::size_t numFrames) const noexcept {
    copyFrames(dest, fromFrame, numFrames);
  }

  /// Analysis thread only. Attempts to consume the next `numFrames`
  /// interleaved frames in write order, advancing the read cursor. Returns
  /// false (and writes nothing) if fewer than `numFrames` are available yet.
  /// If the writer has overwritten frames the reader hadn't consumed yet
  /// (reader fell behind by more than the ring's capacity), the read cursor
  /// is snapped forward to the oldest frame still available.
  bool consumeHop(float* dest, std::size_t numFrames) noexcept;

  /// Analysis thread only. Absolute frame number consumeHop() reads next,
  /// i.e. one past the last frame it returned.
  [[nodiscard]] std::uint64_t readPosition() const noexcept { return readPosition_; }

private:
  void copyFrames(float* dest, std::int64_t fromFrame, std::size_t numFrames) const noexcept;

  struct Packet {
    std::uint64_t startFrame = 0;
    std::int64_t timestampNs = 0;
    std::uint32_t frames = 0;
    std::uint32_t flags = 0; // kGapBefore | kResetBefore
  };
  /// One seqlock slot. `seq` is 2 * (packetNumber + 1) when the slot holds that
  /// packet and is odd while it is being written.
  struct Slot {
    std::atomic<std::uint64_t> seq{0};
    std::atomic<std::uint64_t> startFrame{0};
    std::atomic<std::int64_t> timestampNs{0};
    std::atomic<std::uint64_t> framesAndFlags{0};
  };
  static constexpr std::uint32_t kGapBefore = 1;
  static constexpr std::uint32_t kResetBefore = 2;

  [[nodiscard]] bool loadPacket(std::uint64_t number, Packet& out) const noexcept;
  [[nodiscard]] std::int64_t packetEndNs(const Packet& packet) const noexcept;

  static_assert(std::atomic<float>::is_always_lock_free, "AudioRing needs lock-free float atomics");

  std::size_t capacityFrames_;
  int numChannels_;
  // capacityFrames_ * numChannels_, interleaved. Relaxed atomics: write()
  // may overwrite a slot while a reader copies it (the ring never blocks the
  // audio thread), and readers detect that via writeReserve_ afterwards.
  std::vector<std::atomic<float>> buffer_;

  std::atomic<std::uint64_t> writePosition_{0}; // total frames written so far (published)
  std::atomic<std::uint64_t> writeReserve_{0};  // frames write() may have overwritten, >= writePosition_
  std::uint64_t readPosition_ = 0;              // consumeHop's cursor (reader-owned, not atomic)

  // Timestamp index (MilkDOBS addition).
  std::uint32_t sampleRateHz_;
  std::int64_t gapToleranceNs_;
  std::vector<Slot> slots_;
  std::atomic<std::uint64_t> packetCount_{0}; // published packets
  std::atomic<std::uint64_t> gaps_{0};
  std::atomic<std::uint64_t> resets_{0};
  // Writer-owned continuity state.
  bool havePrevious_ = false;
  bool unstampedWrite_ = false; // write() ran since the last stamped packet
  std::int64_t expectedNextNs_ = 0;
};

} // namespace milkdobs::core
