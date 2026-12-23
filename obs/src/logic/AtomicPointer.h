// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <memory>
#include <utility>

namespace milkdobs::obs {

/// std::atomic<P> without the standard library's support for smart pointers: a lock held for one pointer copy, which is
/// also how the standard libraries that have it do it. No pointee is ever destroyed under the lock.
template <typename P>
class SpinPointer {
public:
  void store(P value, std::memory_order = std::memory_order_seq_cst) { (void)exchange(std::move(value)); }

  P exchange(P value, std::memory_order = std::memory_order_seq_cst) {
    lock();
    std::swap(value_, value);
    unlock();
    return value; // the old one goes in the caller
  }

  [[nodiscard]] P load(std::memory_order = std::memory_order_seq_cst) const {
    lock();
    P copy = value_;
    unlock();
    return copy;
  }

private:
  void lock() const noexcept {
    while (busy_.test_and_set(std::memory_order_acquire)) {
    }
  }
  void unlock() const noexcept { busy_.clear(std::memory_order_release); }

  mutable std::atomic_flag busy_ = ATOMIC_FLAG_INIT;
  P value_;
};

/// P is std::shared_ptr<T> or std::weak_ptr<T>. Apple's libc++ has no std::atomic for them.
#if defined(__cpp_lib_atomic_shared_ptr)
template <typename P>
using AtomicPointer = std::atomic<P>;
#else
template <typename P>
using AtomicPointer = SpinPointer<P>;
#endif

} // namespace milkdobs::obs
