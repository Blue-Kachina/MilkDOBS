// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The module without Qt: no docks, everything else unchanged (docs/06 "Headless OBS or no frontend API").

#include "dock/ControllerDock.h"

namespace milkdobs::obs {

void createControllerDock() {}
void destroyControllerDock() {}
std::vector<std::string> selectedStrips() { return {}; }
void testControllerDock(const std::string&, const std::string&) {}

} // namespace milkdobs::obs
