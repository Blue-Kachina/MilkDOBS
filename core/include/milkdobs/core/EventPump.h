// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bus events handed to a thread of their own. A ControlBus subscriber runs under the bus lock, so a
// front end that serialises and sends (websocket events, OSC feedback) must not do that there: this
// copies the event into a bounded queue and returns. A slow or stuck receiver loses the oldest
// events; it never holds up the bus.

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

#include "milkdobs/core/ControlBus.h"

namespace milkdobs::core {

class EventPump {
public:
  /// Runs under the bus lock: a cheap test, no bus calls.
  using Accept = std::function<bool(const Event&)>;
  /// Runs on the pump's thread, in seq order. May call the bus.
  using Handle = std::function<void(const Event&)>;

  explicit EventPump(std::size_t capacity = 1024) : capacity_(capacity == 0 ? 1 : capacity) {}
  ~EventPump() { stop(); }
  EventPump(const EventPump&) = delete;
  EventPump& operator=(const EventPump&) = delete;

  /// start() and stop() are for one owning thread.
  void start(ControlBus& bus, Accept accept, Handle handle) {
    stop();
    accept_ = std::move(accept);
    handle_ = std::move(handle);
    stopping_ = false;
    thread_ = std::thread([this] { run(); });
    bus_ = &bus;
    subscription_ = bus.subscribe([this](const Event& event) { push(event); });
  }

  /// Returns with the thread joined; events not yet handled are dropped. Never call it from a
  /// Handle.
  void stop() {
    if (bus_ == nullptr) {
      return;
    }
    bus_->unsubscribe(
        subscription_); // under the bus lock: no push() is running or will start afterwards
    bus_ = nullptr;
    {
      const std::lock_guard lock(mutex_);
      stopping_ = true;
      queue_.clear();
    }
    wake_.notify_all();
    thread_.join();
  }

  /// Events lost because the queue was full.
  [[nodiscard]] std::uint64_t dropped() const {
    const std::lock_guard lock(mutex_);
    return dropped_;
  }

private:
  void push(const Event& event) {
    if (accept_ && !accept_(event)) {
      return;
    }
    {
      const std::lock_guard lock(mutex_);
      if (queue_.size() >= capacity_) {
        queue_.pop_front();
        ++dropped_;
      }
      queue_.push_back(event);
    }
    wake_.notify_one();
  }

  void run() {
    std::unique_lock lock(mutex_);
    while (true) {
      wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (stopping_) {
        return;
      }
      const Event event = std::move(queue_.front());
      queue_.pop_front();
      lock.unlock();
      if (handle_) {
        handle_(event);
      }
      lock.lock();
    }
  }

  const std::size_t capacity_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Event> queue_;
  bool stopping_ = false;
  std::uint64_t dropped_ = 0;
  Accept accept_;
  Handle handle_;
  ControlBus* bus_ = nullptr;
  std::uint64_t subscription_ = 0;
  std::thread thread_;
};

} // namespace milkdobs::core
