// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "milkdobs/engine/GlApi.h"

namespace milkdobs::engine {

class FrameTarget;

/// A failure to force, so that each fallback of docs/11 T24 can be tested on a machine where interop works.
enum class InteropFault : std::uint8_t { None, NoExtension, AdapterMismatch, Registration, Publish };

/// What the consumer (OBS) hands to a deck for zero-copy delivery (docs/09 Path W).
struct InteropTarget {
  std::int64_t adapterLuid = 0; ///< adapterLuidOf() the consumer's device.
  /// Legacy shared handles of keyed-mutex RGBA8 textures of the deck's size: one for each slot of the deck's
  /// FrameMailbox (FrameMailbox::slotCountFor). Nobody may hold their mutex; it is only ever taken with key 0.
  std::vector<std::uint32_t> sharedHandles;
  InteropFault forced = InteropFault::None;
  int publishFaultAfter = 120; ///< InteropFault::Publish: this many frames go out first.
};

/// The adapter of an ID3D11Device as one number, or 0 if it cannot be told.
[[nodiscard]] std::int64_t adapterLuidOf(void* d3d11Device) noexcept;

/// The GPU side of Path W, used by FramePublisher in place of its PBOs. Deck GL thread only, context current.
///
/// capture() blits a frame into a private D3D11 texture that GL can write through WGL_NV_DX_interop2. Once the GPU has
/// finished it, publish() copies it with D3D11 into the shared texture of a mailbox slot. The private texture is there
/// for two reasons: the shared slot is only known when the frame is published, and the keyed mutex is then released by
/// the device that wrote the texture, in the order of its own commands (GL work is not in that order).
///
/// The FrameMailbox decides who owns a slot, so the mutex is never contended in normal use. It orders the two devices'
/// GPU work. Neither side ever waits for it on the CPU (0 ms).
class InteropPublisher {
public:
  static constexpr std::size_t kCaptures = 3;

  /// Null, with the reason for the fallback, if anything is missing or fails.
  [[nodiscard]] static std::unique_ptr<InteropPublisher> create(const GlApi& gl, const InteropTarget& target, int width,
                                                                int height, std::string& reason);
  ~InteropPublisher();
  InteropPublisher(const InteropPublisher&) = delete;
  InteropPublisher& operator=(const InteropPublisher&) = delete;

  /// Copies `from` into private texture `index`, top row first (D3D11's order).
  [[nodiscard]] bool capture(const FrameTarget& from, std::size_t index, std::string& reason);

  enum class Result : std::uint8_t { Published, Busy, Failed };
  /// Copies private texture `index` into shared texture `slot`. Busy: someone holds the mutex, and the slot is unchanged.
  [[nodiscard]] Result publish(std::size_t index, std::size_t slot, std::string& reason);

private:
  struct Impl;
  explicit InteropPublisher(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

} // namespace milkdobs::engine
