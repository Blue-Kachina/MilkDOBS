// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace milkdobs::obs {

/// The plugin's own test hook (CLAUDE.md "How tests touch the user's machine": no input injection).
/// When the environment variable MILKDOBS_TEST_SCRIPT names a file, its steps (logic/AdapterLogic.h
/// parseScript) run on a thread of their own once OBS has finished loading. Every command goes through the
/// ControlBus, like any other front end. Without the variable nothing happens.
void installTestHook();   // obs_module_post_load
void uninstallTestHook(); // obs_module_unload (and the frontend's EXIT event): stops and joins the thread

} // namespace milkdobs::obs
