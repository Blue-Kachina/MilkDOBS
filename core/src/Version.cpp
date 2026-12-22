// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Ported from MilkDAWp2 core/src/Version.cpp@9941b15

#include "milkdobs/core/Version.h"

// Set from the top-level project() version and MILKDOBS_VERSION_LABEL by
// core/CMakeLists.txt.
#if !defined(MILKDOBS_VERSION_MAJOR) || !defined(MILKDOBS_VERSION_MINOR) || !defined(MILKDOBS_VERSION_PATCH) || \
    !defined(MILKDOBS_VERSION_LABEL)
#error "core/CMakeLists.txt must define the MILKDOBS_VERSION_* macros for Version.cpp"
#endif

namespace milkdobs::core {

Version version() noexcept { return Version{MILKDOBS_VERSION_MAJOR, MILKDOBS_VERSION_MINOR, MILKDOBS_VERSION_PATCH}; }

const char* versionString() noexcept { return MILKDOBS_VERSION_LABEL; }

} // namespace milkdobs::core
