// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock (docs/06): the side rack, a master section above one row per source. It owns no state: it reads
// snapshots 30 times a second and sends ControlBus commands. No Qt type appears here, so the rest of the module
// builds without Qt (NoDock.cpp).

#pragma once

#include <string>

namespace milkdobs::obs {

/// Adds the dock to OBS's window. obs_module_load only (UI thread); does nothing without a window.
void createControllerDock();
/// Module unload. The widget itself belongs to OBS's window, which is gone by then.
void destroyControllerDock();
/// Test hook, any thread: "show", "shot <name>" (a PNG in MILKDOBS_TEST_SHOTS), "press <control>",
/// "set <control> <0-1>". It works on the dock's own widgets; no input is sent to the desktop.
void testControllerDock(const std::string& verb, const std::string& text);

} // namespace milkdobs::obs
