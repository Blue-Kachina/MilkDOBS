// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Linux and macOS.

#include "Platform.h"

#include <dlfcn.h>

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace milkdobs::engine {

void* openLibrary(const std::string& path, std::string& error) {
  void* library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (library == nullptr) {
    const char* reason = dlerror();
    error = reason != nullptr ? reason : "dlopen failed";
  }
  return library;
}

void* librarySymbol(void* library, const char* name) noexcept { return dlsym(library, name); }

void closeLibrary(void* library) noexcept { dlclose(library); }

// Linux lets a normal user lower a thread's priority but not raise it again (RLIMIT_NICE), so a deck that was CUE once
// would stay slow as LIVE. Until M8 and M9 measure something better, every deck keeps the priority it was born with.
void setThreadPriority(std::thread&, int) noexcept {}
void setCurrentThreadPriority(int) noexcept {}

void spinPause() noexcept {
#if defined(__x86_64__) || defined(__i386__)
  _mm_pause();
#elif defined(__aarch64__)
  __asm__ __volatile__("yield");
#endif
}

} // namespace milkdobs::engine
