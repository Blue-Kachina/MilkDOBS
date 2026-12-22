// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Module entry (docs/05 "Registration"). The module stem, folder and binary name is `milkdobs` (persisted).

#include <obs-module.h>

#include "Compositor.h"
#include "FrontendHotkeys.h"
#include "OscServer.h"
#include "Runtime.h"
#include "TestHook.h"
#include "VisualizerSource.h"
#include "WebsocketVendor.h"
#include "dock/ControllerDock.h"
#include "dock/LibraryDock.h"
#include "milkdobs/core/Version.h"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("milkdobs", "en-US")

MODULE_EXPORT const char* obs_module_name(void) { return "MilkDOBS"; }
MODULE_EXPORT const char* obs_module_description(void) { return "projectM visualizer with live preset switching"; }

bool obs_module_load(void) {
  milkdobs::obs::Runtime::create(); // projectM and GL start lazily, with the first source (OBS starts fast)
  milkdobs::obs::loadEffects(); // once, here: creating a source then compiles no shader on OBS's graphics thread
  milkdobs::obs::registerVisualizerSource();
  milkdobs::obs::registerFrontendHotkeys();
  milkdobs::obs::createControllerDock();
  milkdobs::obs::createLibraryDock();
  blog(LOG_INFO, "[milkdobs] module loaded (version %s)", milkdobs::core::versionString());
  return true;
}

void obs_module_post_load(void) {
  milkdobs::obs::startWebsocketVendor(); // obs-websocket takes vendors only now
  milkdobs::obs::startOscServer();
  milkdobs::obs::installTestHook();
}

void obs_module_unload(void) {
  milkdobs::obs::uninstallTestHook();
  milkdobs::obs::destroyControllerDock();
  milkdobs::obs::destroyLibraryDock();
  milkdobs::obs::stopOscServer();
  milkdobs::obs::stopWebsocketVendor();
  milkdobs::obs::unregisterFrontendHotkeys();
  milkdobs::obs::Runtime::destroy(); // after every source is gone; projectM is unloaded with the last deck
  milkdobs::obs::freeEffects();
  blog(LOG_INFO, "[milkdobs] module unloaded");
}
