// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Linux and macOS: no zero-copy delivery yet (docs/09 "Path L", "Path M"). Every deck reads its frames back.

#include "milkdobs/engine/InteropPublisher.h"

#include <utility>

namespace milkdobs::engine {

namespace {
constexpr const char* kReason = "zero-copy delivery is only available on Windows";
}

struct InteropPublisher::Impl {};

InteropPublisher::InteropPublisher(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
InteropPublisher::~InteropPublisher() = default;

std::int64_t adapterLuidOf(void*) noexcept { return 0; }

std::unique_ptr<InteropPublisher> InteropPublisher::create(const GlApi&, const InteropTarget&, int, int, std::string& reason) {
  reason = kReason;
  return nullptr;
}

bool InteropPublisher::capture(const FrameTarget&, std::size_t, std::string& reason) {
  reason = kReason;
  return false;
}

InteropPublisher::Result InteropPublisher::publish(std::size_t, std::size_t, std::string& reason) {
  reason = kReason;
  return Result::Failed;
}

} // namespace milkdobs::engine
