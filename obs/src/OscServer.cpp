// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <winsock2.h>
#include <ws2tcpip.h>

#include "OscServer.h"

#include <obs-module.h>
#include <util/platform.h>

#include <array>
#include <atomic>
#include <string>
#include <thread>

#include "Runtime.h"
#include "milkdobs/core/OscInput.h"

namespace milkdobs::obs {

namespace {

constexpr double kMaxMessagesPerSecond = 500.0; // eight faders at 60 Hz; the rest of a flood is dropped (T42)

std::thread gThread;
std::atomic<bool> gStop{false};
SOCKET gSocket = INVALID_SOCKET;

void listen() {
  std::array<std::byte, 8192 + 1> buffer{};
  core::RateLimiter limiter(kMaxMessagesPerSecond);
  std::uint64_t received = 0;
  std::uint64_t dropped = 0;
  std::uint64_t applied = 0;
  while (!gStop.load(std::memory_order_acquire)) {
    const int n = recvfrom(gSocket, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0, nullptr, nullptr);
    if (n <= 0) {
      continue; // the 200 ms timeout, an empty or oversized packet, or a reset from an earlier peer
    }
    ++received;
    if (!limiter.allow(static_cast<std::int64_t>(os_gettime_ns()))) {
      ++dropped;
      continue;
    }
    auto& bus = Runtime::instance().bus();
    for (const auto& message : core::parseOscPacket(std::span(buffer.data(), static_cast<std::size_t>(n)))) {
      for (const auto& command : core::commandsFromOsc(message, bus.strips())) {
        applied += bus.submit(command).outcome != core::Outcome::Rejected ? 1U : 0U;
      }
    }
  }
  blog(LOG_INFO, "[milkdobs] OSC closed: %llu packets, %llu dropped by the rate limit, %llu commands applied",
       static_cast<unsigned long long>(received), static_cast<unsigned long long>(dropped),
       static_cast<unsigned long long>(applied));
}

} // namespace

void startOscServer() {
  bool enabled = false;
  long long port = 9010;
  if (char* path = obs_module_config_path("controller.json")) {
    if (obs_data_t* config = os_file_exists(path) ? obs_data_create_from_json_file(path) : nullptr) {
      obs_data_set_default_int(config, "osc_port", port);
      enabled = obs_data_get_bool(config, "osc_enabled");
      port = obs_data_get_int(config, "osc_port");
      obs_data_release(config);
    }
    bfree(path);
  }
  if (!enabled) {
    return;
  }
  if (port < 1024 || port > 65535) {
    blog(LOG_WARNING, "[milkdobs] OSC is off: port %lld is not within 1024-65535", port);
    return;
  }
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    blog(LOG_WARNING, "[milkdobs] OSC is off: no Winsock");
    return;
  }
  gSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<u_short>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const BOOL exclusive = TRUE; // another program must not take the port over silently
  const DWORD timeoutMs = 200;
  if (gSocket == INVALID_SOCKET ||
      setsockopt(gSocket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
      setsockopt(gSocket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs)) != 0 ||
      bind(gSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    blog(LOG_WARNING, "[milkdobs] OSC is off: port %lld could not be opened (error %d)", port, WSAGetLastError());
    if (gSocket != INVALID_SOCKET) {
      closesocket(gSocket);
      gSocket = INVALID_SOCKET;
    }
    WSACleanup();
    return;
  }
  gStop.store(false, std::memory_order_release);
  gThread = std::thread(listen);
  blog(LOG_INFO, "[milkdobs] OSC listening on 127.0.0.1:%lld", port);
}

void stopOscServer() {
  if (!gThread.joinable()) {
    return;
  }
  gStop.store(true, std::memory_order_release);
  gThread.join(); // at most one 200 ms receive timeout; the thread takes no OBS lock
  closesocket(gSocket);
  gSocket = INVALID_SOCKET;
  WSACleanup();
}

} // namespace milkdobs::obs
