// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The hotkey names (docs/05 "Hotkeys for each source", docs/06/07 global and
// per-position hotkeys) and what each one means as ControlBus commands. The OBS
// adapter registers the names and calls buildHotkeyCommands() in each callback;
// it never invents a command of its own (CLAUDE.md: one command set).
//
// The names are persisted in users' OBS profiles: never rename or reuse one.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "milkdobs/core/ControlBus.h"

namespace milkdobs::core {

inline constexpr std::uint32_t kMaxStripPositions = 8; ///< Per-position hotkeys exist for 1..8.

enum class HotkeyScope : std::uint8_t {
  Source,   ///< Registered on a source; acts on that source.
  Global,   ///< A frontend hotkey that does what the matching master button does (within `master_reach`).
  Position, ///< A frontend hotkey for the strip at a slot; follows the slot, not the UUID.
};

/// One command a hotkey sends, before its target is known.
struct HotkeyStep {
  Verb verb = Verb::Cancel;
  std::optional<Toggle> toggle;
  int rateDelta = 0; ///< rate_up / rate_down: +1 or -1 on the LIVE preset's rating.
};

struct HotkeyAction {
  HotkeyScope scope = HotkeyScope::Source;
  std::uint32_t position = 0; ///< Position scope: 1..8.
  std::vector<HotkeyStep> steps; ///< Sent in order. `next` is cue_next then take.
};

/// Every per-source hotkey name, in registration order (pairs list both halves).
[[nodiscard]] const std::vector<std::string>& sourceHotkeyNames();
/// Every global hotkey name, then every strip<N> name for N = 1..8.
[[nodiscard]] const std::vector<std::string>& frontendHotkeyNames();

/// The action behind a hotkey name, or nullopt for a name that isn't MilkDOBS's.
[[nodiscard]] std::optional<HotkeyAction> parseHotkey(std::string_view name);

/// The commands to submit for `action`. `target` is the source for Source scope;
/// ignored for Global (Master; All for panic; the Leader for tap); for Position scope the caller
/// resolves the slot and passes the strip. `currentRating` is the LIVE preset's
/// rating, used by the rate steps. Origin is always Hotkey.
[[nodiscard]] std::vector<Command> buildHotkeyCommands(const HotkeyAction& action, const Target& target,
                                                       int currentRating = 0);

} // namespace milkdobs::core
