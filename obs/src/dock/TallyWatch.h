// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// docs/11 T31, "correct within 1 UI tick", without a clock: the test hook samples what OBS says about every strip many
// times per tick, and counts the ticks until the rack shows it. Not part of the product's behaviour.

#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>

namespace milkdobs::obs {

class TallyWatch {
public:
  struct Result {
    std::uint64_t changes = 0; ///< Times OBS's answer for a strip changed.
    std::uint64_t maxLag = 0;  ///< The most ticks until the row said the same.
    std::uint64_t behind = 0;  ///< Rows that say something else now.
  };

  /// `truth`: what the row has to say, by OBS. `shown`: what it says. `tick`: rack refreshes so far.
  void sample(const std::string& id, const std::string& truth, const std::string& shown, std::uint64_t tick) {
    const auto [it, first] = strips_.try_emplace(id);
    Strip& strip = it->second;
    if (!first && strip.truth != truth) {
      ++changes_;
      behind(strip, tick);
    } else if (truth != shown) {
      behind(strip, tick);
    }
    strip.truth = truth;
    if (strip.behind && truth == shown) {
      maxLag_ = std::max(maxLag_, tick - strip.since);
      strip.behind = false;
    }
  }

  [[nodiscard]] Result result() const {
    Result out{changes_, maxLag_, 0};
    for (const auto& [id, strip] : strips_) {
      out.behind += strip.behind ? 1 : 0;
    }
    return out;
  }

private:
  struct Strip {
    std::string truth;
    bool behind = false;
    std::uint64_t since = 0; // the first tick count at which the row was wrong; another change does not move it
  };
  static void behind(Strip& strip, std::uint64_t tick) {
    if (!strip.behind) {
      strip.behind = true;
      strip.since = tick;
    }
  }

  std::map<std::string, Strip> strips_;
  std::uint64_t changes_ = 0;
  std::uint64_t maxLag_ = 0;
};

} // namespace milkdobs::obs
