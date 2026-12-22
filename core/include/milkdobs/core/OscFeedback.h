// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// OSC out (docs/07 "OSC", feedback), without sockets:
//
//   /milkdobs/<position>/beat i       the beat count, on each beat (as MilkDAWp2's OscRemote)
//   /milkdobs/<position>/preset s     the preset now playing, by name
//   /milkdobs/<position>/cue_state s  empty, preparing, ready, armed or failed

#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/OscInput.h"

namespace milkdobs::core {

/// One OSC message as a datagram. Whole numbers go as 'i', other numbers as 'f'.
[[nodiscard]] std::vector<std::byte> encodeOscMessage(const OscMessage& message);

/// What a bus event reports over OSC, or nothing. `strips` supplies the position; an unknown strip
/// gives nothing.
[[nodiscard]] std::optional<OscMessage> oscFeedback(const Event& event,
                                                    const std::vector<StripInfo>& strips);

} // namespace milkdobs::core
