// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

#include "milkdobs/core/PresetMetadata.h"

namespace milkdobs::obs {

/// What is known about one preset file. No Qt: the library store answers with it too.
struct PresetFacts {
  std::string id; ///< Its absolute path; empty: there is none.
  core::PresetInfo info;
  std::vector<std::string> folderTags;
  double lastPrepareMs = 0.0; ///< Since OBS started; 0: not yet.
};

} // namespace milkdobs::obs
