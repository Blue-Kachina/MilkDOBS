// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>

namespace milkdobs::obs {

// What the module needs from the OS besides OBS. OsSupport.Windows.cpp or OsSupport.Posix.cpp is built.

/// The environment variable `name`, empty when it is not set.
[[nodiscard]] std::string environmentValue(const char* name);

/// The folder of this module's binary, in UTF-8 with '/', without a trailing slash; empty if it cannot be told.
[[nodiscard]] std::string moduleDirectory();

/// For the test hook: how many threads this process has; 0 if unknown.
[[nodiscard]] std::size_t processThreads();

/// For the test hook: this process's threads, handles and memory, as "name=value ..." with the same names on every OS
/// (the host scripts read them). What an OS does not have is 0; -1 means unknown.
[[nodiscard]] std::string processResources();

/// For the test hook: asks OBS's main window to close, as its close button does. No input injection. OBS UI thread.
void closeMainWindow();

} // namespace milkdobs::obs
