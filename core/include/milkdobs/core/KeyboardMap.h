// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock's keys (docs/06 "Keyboard"), which work only while the dock has the focus.
// The dock turns a Qt key event into a KeyPress; what it means is decided here.

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "milkdobs/core/RackModel.h"

namespace milkdobs::core {

enum class Key : std::uint8_t {
  Other,
  Digit,
  Space,
  Left,
  Right,
  Backspace,
  R,
  H,
  B,
  Enter,
  Escape,
  Slash
};

struct KeyPress {
  Key key = Key::Other;
  std::uint8_t digit = 0; ///< With Key::Digit: the number on the key.
  bool ctrl = false;
  bool shift = false;
  bool alt = false;
  /// A held key. It does nothing: a second TAKE would fire what the first only armed.
  bool autoRepeat = false;
};

enum class KeyScope : std::uint8_t { Selection, Master };

struct KeyAction {
  enum class Kind : std::uint8_t { Select, Transport, FocusSearch };
  Kind kind = Kind::Transport;
  std::uint8_t position = 0; ///< Select: the strip's number.
  bool add = false;          ///< Select: add to the selection instead of replacing it.
  RackAction action = RackAction::Take;
  KeyScope scope = KeyScope::Selection;
};

/// Nothing for a key or a combination that is not in the table: the dock then passes the event on.
[[nodiscard]] std::optional<KeyAction> mapKey(const KeyPress& press) noexcept;

/// Does what the key says: selects in `rack`, or gives the commands to submit (none when nothing is
/// selected). FocusSearch is the dock's own business and gives nothing.
[[nodiscard]] std::vector<Command> applyKey(const KeyAction& action, RackList& rack);

} // namespace milkdobs::core
