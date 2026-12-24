// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The module without Qt: no library dock. The store still opens, so that `rate` and `tag` are kept.

#include "dock/LibraryDock.h"

#include <obs-module.h>

#include "dock/LibraryDock.Store.h"

namespace milkdobs::obs {

void createLibraryDock() {
  std::string metadata;
  if (char* path = obs_module_config_path("preset-metadata.txt")) {
    metadata = path;
    bfree(path);
  }
  LibraryStore::instance().open(metadata);
}
void destroyLibraryDock() {
  LibraryStore::instance().close();
}
void setLibrarySelection(std::vector<core::StripId>) {}
void setLibraryCursorStrip(core::StripId) {}
void focusLibrarySearch() {}
void setLibraryFilter(const core::PresetFilter&) {}
void testLibraryDock(const std::string&, const std::string&) {}

} // namespace milkdobs::obs
