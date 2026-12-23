// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Platform.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace milkdobs::engine {

namespace {

std::wstring widen(const std::string& text) {
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  std::wstring out(static_cast<std::size_t>(size > 0 ? size - 1 : 0), L'\0');
  if (size > 1) {
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
  }
  return out;
}

} // namespace

void* openLibrary(const std::string& path, std::string& error) {
  HMODULE module = LoadLibraryExW(widen(path).c_str(), nullptr,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (module == nullptr) {
    error = "error " + std::to_string(GetLastError());
  }
  return module;
}

void* librarySymbol(void* library, const char* name) noexcept {
  return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name));
}

void closeLibrary(void* library) noexcept { FreeLibrary(static_cast<HMODULE>(library)); }

void setThreadPriority(std::thread& thread, int priority) noexcept { SetThreadPriority(thread.native_handle(), priority); }

void setCurrentThreadPriority(int priority) noexcept { SetThreadPriority(GetCurrentThread(), priority); }

void spinPause() noexcept { YieldProcessor(); }

} // namespace milkdobs::engine
