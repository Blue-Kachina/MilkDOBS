// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The source's persisted settings (docs/05-obs-source.md): keys, defaults,
// validation and migration. The OBS adapter converts obs_data to and from a
// SettingsMap; everything else lives here and is testable without OBS.
//
// The key names, enum spellings and `settings_version` are a persisted
// contract: old values must keep decoding. Add keys; never rename or reuse one.

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace milkdobs::core {

/// A value as obs_data carries it. `monostate` means "present but null/unsupported".
using SettingValue = std::variant<std::monostate, bool, std::int64_t, double, std::string>;
/// Top-level keys only. Nested objects and arrays are not settings and are dropped on parse.
using SettingsMap = std::map<std::string, SettingValue, std::less<>>;

inline constexpr std::int64_t kSettingsVersion = 2;

enum class IssueKind : std::uint8_t {
  WrongType,    ///< Not the type the key needs.
  OutOfRange,   ///< Right type, outside the allowed range (or not finite).
  UnknownEnum,  ///< Not one of the key's spellings.
  BadText,      ///< Too long, or contains a control character.
  NewerVersion, ///< The document was written by a newer MilkDOBS.
  Migrated,     ///< The document was upgraded from an older version (informational).
};

struct Issue {
  std::string key;
  IssueKind kind = IssueKind::WrongType;
  std::string detail;
};

/// A fully validated set of settings: every known key is present, with a legal value.
struct Settings {
  SettingsMap values;

  [[nodiscard]] bool boolean(std::string_view key) const;
  [[nodiscard]] std::int64_t integer(std::string_view key) const;
  [[nodiscard]] double number(std::string_view key) const;
  [[nodiscard]] const std::string& text(std::string_view key) const;
};

struct LoadResult {
  Settings settings;
  std::vector<Issue> issues;
  /// Keys this version does not know. Kept so a newer or add-on document is not
  /// stripped when it is saved again.
  SettingsMap extras;
  std::int64_t sourceVersion = 0; ///< What the document said (0 when it did not).
  bool migrated = false;
};

/// Every known key at its default, with `settings_version` set.
[[nodiscard]] Settings defaultSettings();

/// Validates and migrates. Never throws and never fails: a missing, mistyped or
/// out-of-range key takes its default and (unless merely missing) is reported.
[[nodiscard]] LoadResult loadSettings(const SettingsMap& document);

/// Settings plus extras, ready to hand to obs_data.
[[nodiscard]] SettingsMap toMap(const LoadResult& loaded);
[[nodiscard]] SettingsMap toMap(const Settings& settings);

/// The known keys, for the adapter (defaults registration) and for tooling.
struct KeyInfo {
  std::string_view name;
  enum class Type : std::uint8_t { Bool, Int, Float, Text, Enum, Quality } type;
};
[[nodiscard]] const std::vector<KeyInfo>& knownKeys();

// --- A small JSON reader and writer for SettingsMap -----------------------------
struct JsonLimits {
  std::size_t maxBytes = 1u << 20;       ///< Whole document.
  std::size_t maxStringBytes = 1u << 16; ///< One string value or key.
  int maxDepth = 32;                     ///< Nesting that is skipped over.
  std::size_t maxKeys = 4096;
};

/// Parses one JSON object. Nested objects/arrays are skipped (and not returned).
/// Returns nullopt for anything that is not a well-formed object within the limits.
/// Never throws.
[[nodiscard]] std::optional<SettingsMap> parseJsonObject(std::string_view json, const JsonLimits& limits = {}) noexcept;

/// Deterministic output: keys sorted, shortest round-trip numbers.
[[nodiscard]] std::string toJson(const SettingsMap& map);

} // namespace milkdobs::core
