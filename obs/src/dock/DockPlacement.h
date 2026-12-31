// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Where a dock of ours is: floating, docked or closed. The same for both docks. UI thread.

#pragma once

class QDockWidget;
class QWidget;

namespace milkdobs::obs {

/// How a dock floats when it has no window of its own yet.
struct FloatPlace {
  int width = 420; ///< docs/06: opens narrow, in a window of its own
  int height = 960;
  int fromRight = 0; ///< How many docks of this width there is room for at its right.
};

/// The OBS dock that `content` is in, or nullptr.
[[nodiscard]] QDockWidget* dockOf(const QWidget* content);
[[nodiscard]] bool dockFloats(const QWidget* content);
/// A window of its own over the right part of OBS's window, all of it on that screen: Windows paints nothing beyond the
/// edge.
void floatBesideWindow(QDockWidget* dock, const FloatPlace& place);
/// Off: where it was docked last, or at the right side.
void setDockFloating(const QWidget* content, bool on, const FloatPlace& place);
/// As OBS's own close button does it.
void closeDockOf(const QWidget* content);

} // namespace milkdobs::obs
