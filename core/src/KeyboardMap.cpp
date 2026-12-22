// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/KeyboardMap.h"

namespace milkdobs::core {

std::optional<KeyAction> mapKey(const KeyPress& press) noexcept {
  if (press.alt || press.autoRepeat) {
    return std::nullopt;
  }
  const bool plain = !press.ctrl && !press.shift;
  const auto transport = [](RackAction action, KeyScope scope = KeyScope::Selection) {
    KeyAction out;
    out.action = action;
    out.scope = scope;
    return std::optional<KeyAction>(out);
  };
  switch (press.key) {
    case Key::Digit: { // Shift is ignored: some layouts need it to type a digit.
      if (press.digit < 1 || press.digit > 9) {
        return std::nullopt;
      }
      KeyAction out;
      out.kind = KeyAction::Kind::Select;
      out.position = press.digit;
      out.add = press.ctrl;
      return out;
    }
    case Key::Space:
      if (press.ctrl) {
        return std::nullopt;
      }
      return transport(press.shift ? RackAction::Cut : RackAction::Take);
    case Key::Left:
      return plain ? transport(RackAction::Prev) : std::nullopt;
    case Key::Right:
      return plain ? transport(RackAction::Next) : std::nullopt;
    case Key::Backspace:
      return plain ? transport(RackAction::Back) : std::nullopt;
    case Key::R:
      return plain ? transport(RackAction::Random) : std::nullopt;
    case Key::H:
      return plain ? transport(RackAction::Hold) : std::nullopt;
    case Key::B:
      if (press.ctrl) {
        return std::nullopt;
      }
      return transport(RackAction::Blackout, press.shift ? KeyScope::Master : KeyScope::Selection);
    case Key::Enter:
      return plain ? transport(RackAction::TakeAll, KeyScope::Master) : std::nullopt;
    case Key::Escape:
      if (plain) {
        return transport(RackAction::Cancel);
      }
      // Not with Ctrl: Windows takes Ctrl+Esc and Ctrl+Shift+Esc (D36).
      return !press.ctrl ? transport(RackAction::Panic, KeyScope::Master) : std::nullopt;
    case Key::Slash: { // Shift is ignored: some layouts need it to type "/".
      if (press.ctrl) {
        return std::nullopt;
      }
      KeyAction out;
      out.kind = KeyAction::Kind::FocusSearch;
      return out;
    }
    case Key::Other:
      break;
  }
  return std::nullopt;
}

std::vector<Command> applyKey(const KeyAction& action, RackList& rack) {
  switch (action.kind) {
    case KeyAction::Kind::Select:
      rack.selectPosition(action.position, action.add);
      return {};
    case KeyAction::Kind::FocusSearch:
      return {};
    case KeyAction::Kind::Transport:
      break;
  }
  if (action.scope == KeyScope::Master) {
    return rackCommands(action.action, TargetMaster{}); // Panic reaches every strip even so
  }
  const auto target = rack.selectionTarget(action.action);
  return target ? rackCommands(action.action, *target) : std::vector<Command>{};
}

} // namespace milkdobs::core
