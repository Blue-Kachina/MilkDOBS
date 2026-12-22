// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock's decisions that need no Qt (docs/06): which commands a button sends, and how a snapshot reads.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "milkdobs/core/ControlBus.h"

namespace milkdobs::core {

/// The rack's plain buttons. Controls with a value (fade, macros, quantize, ...) send one `set` themselves.
enum class RackAction : std::uint8_t { Prev, Next, Random, Back, Take, Cut, TakeAll, Shuffle, Hold, Blackout, Tap, Panic };

/// docs/06's table "Every control in the rack": one-step actions are a cue and a take. `Panic` always reaches all
/// strips and `Tap` the leader, whatever the target is.
[[nodiscard]] std::vector<Command> rackCommands(RackAction action, const Target& target);

/// A preset's name as shown: the file name without folder and extension.
[[nodiscard]] std::string presetTitle(std::string_view idOrPath);

/// The beat being played, 0 for the downbeat; nothing without a clock. `clock` may be a few beats old.
[[nodiscard]] std::optional<std::uint32_t> beatInBarAt(const ClockView& clock, std::int64_t nowNs) noexcept;

/// The quantize value that every strip the master reaches has, or nothing when they differ or there are none.
[[nodiscard]] std::optional<Quantize> commonQuantize(const std::vector<StripInfo>& strips, MasterReach reach) noexcept;

/// Copies text into a snapshot field. A name that does not fit is cut between characters, never inside one (UTF-8).
template <std::size_t N> void copySnapshotText(char (&dst)[N], std::string_view src) noexcept {
  std::size_t n = src.size();
  if (n > N - 1) {
    n = N - 1;
    while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0U) == 0x80U) {
      --n;
    }
  }
  std::memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

} // namespace milkdobs::core
