// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace milkdobs::obs {

/// The OSC listener (docs/07 "OSC"): off unless `plugin_config/milkdobs/controller.json` says
/// {"osc_enabled": true, "osc_port": 9010}. It binds 127.0.0.1 only.
void startOscServer();
void stopOscServer();

} // namespace milkdobs::obs
