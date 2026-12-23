// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OsSupport.h"

#include <obs-frontend-api.h>
#include <obs-module.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <dxgi1_4.h>
#include <psapi.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>

namespace milkdobs::obs {

namespace {

/// This process's video memory on the first adapter (the one OBS uses unless told otherwise), in MB; -1 if unknown.
double processVideoMemoryMb() {
  double mb = -1.0;
  IDXGIFactory4* factory = nullptr;
  if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    IDXGIAdapter1* adapter = nullptr;
    if (SUCCEEDED(factory->EnumAdapters1(0, &adapter))) {
      IDXGIAdapter3* adapter3 = nullptr;
      if (SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3)))) {
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
          mb = static_cast<double>(info.CurrentUsage) / 1048576.0;
        }
        adapter3->Release();
      }
      adapter->Release();
    }
    factory->Release();
  }
  return mb;
}

} // namespace

std::string environmentValue(const char* name) {
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return {};
  }
  std::string out(value);
  std::free(value);
  return out;
}

std::string moduleDirectory() {
  HMODULE self = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&moduleDirectory), &self) == FALSE) {
    return {};
  }
  wchar_t buffer[MAX_PATH * 2] = {};
  const DWORD n = GetModuleFileNameW(self, buffer, static_cast<DWORD>(std::size(buffer)));
  if (n == 0 || n >= std::size(buffer)) {
    return {};
  }
  const std::u8string dir = std::filesystem::path(buffer).parent_path().generic_u8string();
  return {reinterpret_cast<const char*>(dir.data()), dir.size()};
}

std::size_t processThreads() {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return 0;
  }
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  std::size_t count = 0;
  const DWORD self = GetCurrentProcessId();
  for (BOOL ok = Thread32First(snapshot, &entry); ok != FALSE; ok = Thread32Next(snapshot, &entry)) {
    count += entry.th32OwnerProcessID == self ? 1 : 0;
  }
  CloseHandle(snapshot);
  return count;
}

std::string processResources() {
  const HANDLE self = GetCurrentProcess();
  DWORD handles = 0;
  GetProcessHandleCount(self, &handles);
  PROCESS_MEMORY_COUNTERS_EX memory{};
  GetProcessMemoryInfo(self, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
  char text[200] = {};
  std::snprintf(text, sizeof(text), "threads=%zu handles=%lu gdi=%lu user=%lu private_mb=%.1f vram_mb=%.1f", processThreads(),
                handles, GetGuiResources(self, GR_GDIOBJECTS), GetGuiResources(self, GR_USEROBJECTS),
                static_cast<double>(memory.PrivateUsage) / 1048576.0, processVideoMemoryMb());
  return text;
}

void closeMainWindow() {
  // The main window's current handle: Qt may have re-created it since loading. A window message to OBS's own window.
  auto* window = static_cast<HWND>(obs_frontend_get_main_window_handle());
  const BOOL valid = window != nullptr ? IsWindow(window) : FALSE;
  blog(LOG_INFO, "[milkdobs] test: closing main window %p (valid %d)", static_cast<void*>(window), valid);
  if (valid) {
    PostMessageW(window, WM_CLOSE, 0, 0);
  }
}

} // namespace milkdobs::obs
