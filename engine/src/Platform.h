// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <thread>

namespace milkdobs::engine {

// What the engine needs from the OS besides GL. Platform.Windows.cpp or Platform.Posix.cpp is built.

/// Loads a shared library with its symbols kept to itself; its own folder is searched for its dependencies. Null, with
/// the OS's reason, if that fails. `path` is absolute, in UTF-8.
[[nodiscard]] void* openLibrary(const std::string& path, std::string& error);
[[nodiscard]] void* librarySymbol(void* library, const char* name) noexcept;
void closeLibrary(void* library) noexcept;

/// Win32 meaning: 1 above normal, 0 normal, -1 below normal. Does nothing on Linux and macOS yet (see the file).
void setThreadPriority(std::thread& thread, int priority) noexcept;
void setCurrentThreadPriority(int priority) noexcept;

/// Tells the processor that this is a spin loop.
void spinPause() noexcept;

} // namespace milkdobs::engine
