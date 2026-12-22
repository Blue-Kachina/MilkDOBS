// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace milkdobs::obs {

/// OSC (docs/07 "OSC"), off unless `plugin_config/milkdobs/controller.json` turns it on. The listener:
/// {"osc_enabled": true, "osc_port": 9010}. Feedback, on its own: {"osc_feedback": true, "osc_feedback_port": 9011}.
/// Both use 127.0.0.1 only.
void startOscServer();
void stopOscServer();

} // namespace milkdobs::obs
