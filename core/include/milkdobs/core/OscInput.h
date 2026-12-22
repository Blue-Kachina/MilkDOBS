// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// OSC in (docs/07 "OSC"): a UDP datagram in, ControlBus commands out. No sockets here, and no trust in the bytes:
// anything on the machine can send to a UDP port.
//
//   /milkdobs/<target>/<verb> args…   target: a strip position (1…), "all" (or "*"), "master" or "leader"
//   /milkdobs/<target>/next|prev|random   cue and take, like the dock's buttons
//   /milkdobs/<target>/<setting key> v    short for "set <key> <v>", for layouts that can only send a number
//
// Buttons send 1 when pressed and 0 when released. A verb without arguments ignores a lone 0; hold, blackout and
// shuffle read 1 as on and 0 as off, and toggle when they get no argument.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "milkdobs/core/ControlBus.h"

namespace milkdobs::core {

struct OscMessage {
  std::string address;
  std::vector<std::variant<double, std::string>> args; ///< i, f, h, d, T and F become numbers.
};

/// The messages in one datagram (bundles are flattened; their time tags are ignored). A malformed or oversized
/// packet gives none at all: half a bundle is never applied.
[[nodiscard]] std::vector<OscMessage> parseOscPacket(std::span<const std::byte> packet);

/// The commands a message asks for, in order; none when the address or its arguments mean nothing here.
/// `strips` resolves positions. Origin is Osc.
[[nodiscard]] std::vector<Command> commandsFromOsc(const OscMessage& message, const std::vector<StripInfo>& strips);

/// Keeps a flood (T42) off the bus: at most `perSecond` messages a second, with short bursts allowed.
class RateLimiter {
public:
  explicit RateLimiter(double perSecond) noexcept : rate_(perSecond), tokens_(perSecond) {}
  [[nodiscard]] bool allow(std::int64_t nowNs) noexcept;

private:
  double rate_;
  double tokens_;
  std::int64_t lastNs_ = 0;
};

} // namespace milkdobs::core
