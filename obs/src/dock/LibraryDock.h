// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock (docs/06 "Layout"): the preset list beside the rack. It cues through the
// ControlBus and owns no strip state. No Qt type appears here, so the module builds without Qt
// (LibraryDock.None.cpp).

#pragma once

#include <string>
#include <vector>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/LibraryModel.h"

namespace milkdobs::obs {

/// Opens the library store (ratings, tags, prepare times) and adds the dock. obs_module_load only,
/// after the Runtime.
void createLibraryDock();
/// Module unload, before the Runtime goes: saves and stops the loader.
void destroyLibraryDock();

/// For the controller dock, UI thread: the rows selected there and the row under the cursor, which
/// a cue from the library goes to. With neither set and only one strip, that strip is cued.
void setLibrarySelection(std::vector<core::StripId> selected);
void setLibraryCursorStrip(core::StripId strip);
/// The "/" key (docs/06 "Keyboard").
void focusLibrarySearch();
/// The library lists what `filter` lets through; its own filters are replaced. The dock is shown by whoever calls it.
void setLibraryFilter(const core::PresetFilter& filter);

/// Test hook, any thread; `verb` and `text` are those of a `dock` script step whose name starts
/// with "library.": "press library.show|rescan|cue|row<N>|reach.cursor|reach.selected",
/// "press library.group.<none|folder|author|tag|rating>|foldall|folders.show|folders.all|folders.none|folders.done|filters.clear",
/// "press library.folder.<name>" (its tag on or off; '_' for a space), "set library.search <words>",
/// "set library.tab <0-4>", "set library.tags <tag>", "set library.sort <name|rating|prepare>", "shot library.<name>".
/// Row numbers count presets in the list's order, whatever it is grouped by.
void testLibraryDock(const std::string& verb, const std::string& text);

} // namespace milkdobs::obs
