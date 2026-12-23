// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#endif

#include "OscServer.h"

#include <obs-module.h>
#include <util/platform.h>

#include <array>
#include <atomic>
#include <string>
#include <thread>

#include "Runtime.h"
#include "milkdobs/core/EventPump.h"
#include "milkdobs/core/OscFeedback.h"
#include "milkdobs/core/OscInput.h"

namespace milkdobs::obs {

namespace {

constexpr double kMaxMessagesPerSecond = 500.0; // eight faders at 60 Hz; the rest of a flood is dropped (T42)

// The few places where Winsock and BSD sockets differ.
#ifdef _WIN32
using SocketLength = int;
bool socketsStart() {
  WSADATA wsa;
  return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}
void socketsStop() { WSACleanup(); }
int socketError() { return WSAGetLastError(); }
/// Another program must not take the port over silently.
bool makeExclusive(SOCKET s) {
  const BOOL exclusive = TRUE;
  return setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) == 0;
}
bool setReceiveTimeout(SOCKET s, int ms) {
  const DWORD timeout = static_cast<DWORD>(ms);
  return setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0;
}
#else
using SOCKET = int;
using SocketLength = std::size_t;
constexpr SOCKET INVALID_SOCKET = -1;
bool socketsStart() { return true; }
void socketsStop() {}
int socketError() { return errno; }
void closesocket(SOCKET s) { (void)::close(s); }
bool makeExclusive(SOCKET) { return true; } // it is, unless SO_REUSEADDR or SO_REUSEPORT is set
bool setReceiveTimeout(SOCKET s, int ms) {
  timeval timeout{};
  timeout.tv_usec = ms * 1000; // under a second
  return setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0;
}
#endif

std::thread gThread;
std::atomic<bool> gStop{false};
SOCKET gSocket = INVALID_SOCKET;
SOCKET gFeedbackSocket = INVALID_SOCKET;
core::EventPump* gFeedback = nullptr;

void listen() {
  std::array<std::byte, 8192 + 1> buffer{};
  core::RateLimiter limiter(kMaxMessagesPerSecond);
  std::uint64_t received = 0;
  std::uint64_t dropped = 0;
  std::uint64_t applied = 0;
  while (!gStop.load(std::memory_order_acquire)) {
    const auto n = recvfrom(gSocket, reinterpret_cast<char*>(buffer.data()), static_cast<SocketLength>(buffer.size()), 0,
                            nullptr, nullptr);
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

struct OscConfig {
  bool listen = false;
  long long port = 9010;
  bool feedback = false;
  long long feedbackPort = 9011;
};

OscConfig readConfig() {
  OscConfig out;
  if (char* path = obs_module_config_path("controller.json")) {
    if (obs_data_t* config = os_file_exists(path) ? obs_data_create_from_json_file(path) : nullptr) {
      obs_data_set_default_int(config, "osc_port", out.port);
      obs_data_set_default_int(config, "osc_feedback_port", out.feedbackPort);
      out.listen = obs_data_get_bool(config, "osc_enabled");
      out.port = obs_data_get_int(config, "osc_port");
      out.feedback = obs_data_get_bool(config, "osc_feedback");
      out.feedbackPort = obs_data_get_int(config, "osc_feedback_port");
      obs_data_release(config);
    }
    bfree(path);
  }
  return out;
}

bool portAllowed(long long port) { return port >= 1024 && port <= 65535; }

sockaddr_in loopback(long long port) {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<std::uint16_t>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return address;
}

/// Feedback (docs/07 "OSC"): bus events as datagrams to 127.0.0.1, from a thread of their own.
void startFeedback(long long port) {
  if (!socketsStart()) {
    blog(LOG_WARNING, "[milkdobs] OSC feedback is off: no Winsock");
    return;
  }
  gFeedbackSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (gFeedbackSocket == INVALID_SOCKET) {
    blog(LOG_WARNING, "[milkdobs] OSC feedback is off: no socket (error %d)", socketError());
    socketsStop();
    return;
  }
  gFeedback = new core::EventPump();
  gFeedback->start(
      Runtime::instance().bus(),
      [](const core::Event& event) { // under the bus lock: only the three kinds that are sent
        return std::holds_alternative<core::BeatEvent>(event.payload) ||
               std::holds_alternative<core::PresetChanged>(event.payload) ||
               std::holds_alternative<core::CueState>(event.payload);
      },
      [to = loopback(port)](const core::Event& event) {
        if (const auto message = core::oscFeedback(event, Runtime::instance().bus().strips())) {
          const auto packet = core::encodeOscMessage(*message);
          // Nobody listening is normal: a lost datagram is not an error.
          (void)sendto(gFeedbackSocket, reinterpret_cast<const char*>(packet.data()), static_cast<SocketLength>(packet.size()), 0,
                       reinterpret_cast<const sockaddr*>(&to), sizeof(to));
        }
      });
  blog(LOG_INFO, "[milkdobs] OSC feedback to 127.0.0.1:%lld", port);
}

void stopFeedback() {
  if (gFeedback == nullptr) {
    return;
  }
  gFeedback->stop();
  delete gFeedback;
  gFeedback = nullptr;
  closesocket(gFeedbackSocket);
  gFeedbackSocket = INVALID_SOCKET;
  socketsStop();
}

void startListener(long long port) {
  if (!portAllowed(port)) {
    blog(LOG_WARNING, "[milkdobs] OSC is off: port %lld is not within 1024-65535", port);
    return;
  }
  if (!socketsStart()) {
    blog(LOG_WARNING, "[milkdobs] OSC is off: no Winsock");
    return;
  }
  gSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  const sockaddr_in address = loopback(port);
  if (gSocket == INVALID_SOCKET || !makeExclusive(gSocket) || !setReceiveTimeout(gSocket, 200) ||
      bind(gSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    blog(LOG_WARNING, "[milkdobs] OSC is off: port %lld could not be opened (error %d)", port, socketError());
    if (gSocket != INVALID_SOCKET) {
      closesocket(gSocket);
      gSocket = INVALID_SOCKET;
    }
    socketsStop();
    return;
  }
  gStop.store(false, std::memory_order_release);
  gThread = std::thread(listen);
  blog(LOG_INFO, "[milkdobs] OSC listening on 127.0.0.1:%lld", port);
}

} // namespace

void startOscServer() {
  const OscConfig config = readConfig();
  if (config.listen) {
    startListener(config.port);
  }
  if (!config.feedback) {
    return;
  }
  if (!portAllowed(config.feedbackPort) || (config.listen && config.feedbackPort == config.port)) {
    blog(LOG_WARNING, "[milkdobs] OSC feedback is off: port %lld is not within 1024-65535 or is the listening port",
         config.feedbackPort);
    return;
  }
  startFeedback(config.feedbackPort);
}

void stopOscServer() {
  stopFeedback();
  if (!gThread.joinable()) {
    return;
  }
  gStop.store(true, std::memory_order_release);
  gThread.join(); // at most one 200 ms receive timeout; the thread takes no OBS lock
  closesocket(gSocket);
  gSocket = INVALID_SOCKET;
  socketsStop();
}

} // namespace milkdobs::obs
