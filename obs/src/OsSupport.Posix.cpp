// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Linux and macOS.

#include "OsSupport.h"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <dlfcn.h>
#ifdef __APPLE__
#include <libproc.h>
#include <mach/mach.h>
#include <unistd.h>
#endif

#include <QMetaObject>
#include <QWidget>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace milkdobs::obs {

namespace {

struct Resources {
  long threads = 0;
  long files = 0; ///< Open file descriptors.
  double privateMb = 0.0;
};

#ifdef __APPLE__
Resources readResources() {
  Resources out;
  thread_act_array_t threads = nullptr;
  mach_msg_type_number_t count = 0;
  if (task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS) {
    out.threads = static_cast<long>(count);
    for (mach_msg_type_number_t i = 0; i < count; ++i) {
      mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_act_t));
  }
  const int bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, nullptr, 0); // an upper bound: the size of the table
  out.files = bytes > 0 ? bytes / static_cast<long>(PROC_PIDLISTFD_SIZE) : 0;
  task_vm_info_data_t memory{};
  mach_msg_type_number_t size = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &size) == KERN_SUCCESS) {
    out.privateMb = static_cast<double>(memory.phys_footprint) / 1048576.0;
  }
  return out;
}
#else
Resources readResources() {
  Resources out;
  std::ifstream status("/proc/self/status");
  for (std::string line; std::getline(status, line);) {
    if (line.starts_with("Threads:")) {
      out.threads = std::strtol(line.c_str() + 8, nullptr, 10);
    } else if (line.starts_with("RssAnon:") || line.starts_with("VmSwap:")) { // what no other process shares, in kB
      out.privateMb += static_cast<double>(std::strtol(line.c_str() + 8, nullptr, 10)) / 1024.0;
    }
  }
  std::error_code ec;
  for (std::filesystem::directory_iterator it("/proc/self/fd", ec), end; !ec && it != end; it.increment(ec)) {
    ++out.files;
  }
  return out;
}
#endif

} // namespace

std::string environmentValue(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr ? value : "";
}

std::string moduleDirectory() {
  Dl_info info{};
  if (dladdr(reinterpret_cast<const void*>(&moduleDirectory), &info) == 0 || info.dli_fname == nullptr) {
    return {};
  }
  std::error_code ec;
  const std::filesystem::path file = std::filesystem::absolute(info.dli_fname, ec); // dlopen wants a path, not a name
  return ec ? std::string{} : file.parent_path().string();
}

std::size_t processThreads() { return static_cast<std::size_t>(readResources().threads); }

std::string processResources() {
  const Resources now = readResources();
  char text[200] = {};
  std::snprintf(text, sizeof(text), "threads=%ld handles=%ld gdi=0 user=0 private_mb=%.1f vram_mb=-1.0", now.threads,
                now.files, now.privateMb);
  return text;
}

void closeMainWindow() {
  auto* window = static_cast<QWidget*>(obs_frontend_get_main_window());
  blog(LOG_INFO, "[milkdobs] test: closing main window %p", static_cast<void*>(window));
  if (window != nullptr) {
    QMetaObject::invokeMethod(window, "close", Qt::QueuedConnection); // from the event loop, as a click would
  }
}

} // namespace milkdobs::obs
