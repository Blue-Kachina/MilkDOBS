// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <charconv>
#include <cmath>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace milkdobs::core::detail {

/// parseDouble() without std::from_chars(double), which Apple's libc++ does not have. Built and tested on every OS.
inline std::optional<double> parseDoubleByStream(std::string_view text) {
  // What from_chars reads as a finite number; a stream alone would also take spaces, a plus sign and hexadecimal.
  if (text.empty() || text.front() == '+' || text.find_first_not_of("0123456789+-.eE") != std::string_view::npos) {
    return std::nullopt;
  }
  std::istringstream in{std::string(text)};
  in.imbue(std::locale::classic()); // a host may have set a decimal comma
  double value = 0.0;
  in >> value;
  return !in.fail() && in.peek() == std::istringstream::traits_type::eof() && std::isfinite(value) ? std::optional(value)
                                                                                                   : std::nullopt;
}

/// The finite number that `text` is as a whole, or nothing.
inline std::optional<double> parseDouble(std::string_view text) {
#if defined(__cpp_lib_to_chars)
  double value = 0.0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
  return r.ec == std::errc{} && r.ptr == text.data() + text.size() && std::isfinite(value) ? std::optional(value)
                                                                                            : std::nullopt;
#else
  return parseDoubleByStream(text);
#endif
}

} // namespace milkdobs::core::detail
