// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock (docs/06) as OBS sees it. The widgets are in RackWidget.*, which knows nothing of OBS; this is
// what answers them from the Runtime. No Qt type appears here, so the rest of the module builds without Qt
// (NoDock.cpp).

#pragma once

#include <string>
#include <vector>

namespace milkdobs::obs {

/// Adds the dock to OBS's window. obs_module_load only (UI thread); does nothing without a window.
void createControllerDock();
/// Module unload. The widget itself belongs to OBS's window, which is gone by then.
void destroyControllerDock();
/// The source UUIDs selected in the rack, in position order: what the library cues into. UI thread only; empty
/// without a dock.
[[nodiscard]] std::vector<std::string> selectedStrips();
/// Test hook, any thread: "show", "shot <name>" (a PNG in MILKDOBS_TEST_SHOTS), "press <control>" (also
/// "key.<name>", "select.<n>", "menu.<entry>", "size.<w>x<h>") and "set <control> <value>". It works on the dock's
/// own widgets; no input is sent to the desktop.
void testControllerDock(const std::string& verb, const std::string& text);

} // namespace milkdobs::obs
