// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Ported from MilkDAWp2 engine/include/milkdawp/engine/PresetCompileTimeCache.h@9941b15
// (moved to core: it needs no GL and the Director's lookahead reads it, docs/04 section 3).

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>

namespace milkdobs::core {

/// Per-preset load time (projectM parse + shader compile, measured on the CUE
/// deck and reported with its READY state), learned over the session and keyed
/// by preset ID so a folder rescan doesn't lose it. The Director reads it to
/// decide how early a cue must start before a boundary (docs/04 section 3).
///
/// Director-thread only (no locking): the last-measured value for each ID.
/// A slow preset is recorded with a value no smaller than the time it was seen
/// to need, so the next lookahead for it is longer, never shorter.
class PresetCompileTimeCache {
public:
  void record(const std::string& presetId, float loadTimeMs) {
    if (!presetId.empty() && loadTimeMs >= 0.0f) { // also rejects NaN
      times_[presetId] = loadTimeMs;
    }
  }

  /// Raises the stored value to `loadTimeMs` if that is larger (a slip proved the
  /// preset needs at least that long); never lowers it.
  void recordAtLeast(const std::string& presetId, float loadTimeMs) {
    if (presetId.empty() || !(loadTimeMs >= 0.0f)) {
      return;
    }
    auto& slot = times_[presetId];
    if (loadTimeMs > slot) {
      slot = loadTimeMs;
    }
  }

  /// The last-measured load time for `presetId`, or nullopt if never measured.
  [[nodiscard]] std::optional<float> estimateMs(const std::string& presetId) const {
    const auto it = times_.find(presetId);
    if (it == times_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  [[nodiscard]] std::size_t size() const noexcept { return times_.size(); }

private:
  std::unordered_map<std::string, float> times_;
};

} // namespace milkdobs::core
