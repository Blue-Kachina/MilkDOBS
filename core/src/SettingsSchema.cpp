// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/SettingsSchema.h"

#include "milkdobs/core/FrameMailbox.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

#include "ParseDouble.h"

namespace milkdobs::core {

namespace {

using Type = KeyInfo::Type;

struct Spec {
  std::string_view name;
  Type type;
  SettingValue def;
  double min = 0.0;
  double max = 0.0;
  std::vector<std::string_view> names; // Enum spellings
  std::int64_t zeroOr = 0;             // Int: 0 is allowed, otherwise the value must be at least this
  std::size_t maxLen = 4096;           // Text
  bool token = false;                  // Text: [a-z0-9_]{1,32}, forward-compatible names
};

Spec boolean(std::string_view name, bool def) { return {name, Type::Bool, def, 0, 0, {}, 0, 0, false}; }
Spec integer(std::string_view name, std::int64_t def, std::int64_t min, std::int64_t max, std::int64_t zeroOr = 0) {
  return {name, Type::Int, def, static_cast<double>(min), static_cast<double>(max), {}, zeroOr, 0, false};
}
Spec real(std::string_view name, double def, double min, double max) {
  return {name, Type::Float, def, min, max, {}, 0, 0, false};
}
Spec text(std::string_view name, std::size_t maxLen = 4096) {
  return {name, Type::Text, std::string{}, 0, 0, {}, 0, maxLen, false};
}
Spec tokenText(std::string_view name, std::string def) {
  return {name, Type::Text, std::move(def), 0, 0, {}, 0, 32, true};
}
Spec choice(std::string_view name, std::vector<std::string_view> names, std::string_view def) {
  return {name, Type::Enum, std::string(def), 0, 0, std::move(names), 0, 0, false};
}

const std::vector<Spec>& specs() {
  static const std::vector<Spec> table = [] {
    std::vector<Spec> s;
    s.push_back(integer("settings_version", kSettingsVersion, 0, std::numeric_limits<std::int32_t>::max()));

    // Audio
    s.push_back(text("audio_source_uuid", 256));
    s.push_back(text("audio_source_name", 1024));
    s.push_back(boolean("audio_ignore_mute", true));
    s.push_back(real("audio_gain_db", 0.0, -24.0, 24.0));
    s.push_back(integer("visual_offset_ms", 0, -200, 500));

    // Output
    s.push_back(choice("size_mode", {"canvas", "custom"}, "canvas"));
    s.push_back(integer("width", 1920, 16, 8192));
    s.push_back(integer("height", 1080, 16, 8192));
    s.push_back({"quality", Type::Quality, std::string("auto"), 25, 100, {}, 0, 0, false});
    s.push_back(boolean("show_status", true));
    // v2 (D16): frames kept in reserve between a deck and OBS. Each one adds a frame of latency. 0 is off.
    s.push_back(integer("delivery_slack_frames", 1, 0, FrameMailbox::kMaxSlackFrames));
    // How frames reach OBS (docs/09 "Frame delivery"). Readback stays the default until T21 passes with zero-copy.
    s.push_back(choice("delivery_path", {"readback", "zero_copy"}, "readback"));

    // Presets
    s.push_back(text("preset_folder"));
    s.push_back(text("preset_current"));
    s.push_back(choice("selection", {"sequential", "shuffle", "weighted"}, "sequential"));
    // Which of the folder's presets Next, Random and auto pick from (docs/06 "Filters").
    s.push_back(text("filter_text", 120));
    s.push_back(choice("filter_show", {"all", "favourites", "rated", "recent", "originals"}, "all"));
    s.push_back(text("tag_filter", 512));

    // Transitions
    s.push_back(choice("auto_mode", {"manual", "timed", "beat", "hybrid", "energy"}, "hybrid"));
    s.push_back(integer("interval_bars", 8, 1, 64));
    s.push_back(real("interval_seconds", 30.0, 1.0, 3600.0));
    s.push_back(integer("jitter_pct", 20, 0, 100));
    s.push_back(choice("quantize", {"now", "beat", "bar", "2bars", "4bars", "8bars", "drop"}, "bar"));
    s.push_back(choice("take_style", {"blend", "cut"}, "blend"));
    s.push_back(real("blend_beats", 2.0, 0.25, 64.0));
    s.push_back(real("blend_seconds", 2.0, 0.05, 60.0));
    s.push_back(tokenText("blend_curve", "crossfade"));
    s.push_back(boolean("burn_continuity", true));
    s.push_back(boolean("follow_leader", false));

    // Look
    for (const std::string_view macro :
         {"macro_1", "macro_2", "macro_3", "macro_4", "macro_5", "macro_6", "macro_7", "macro_8"}) {
      s.push_back(real(macro, 0.0, 0.0, 1.0));
    }
    // The preset macro_1 to macro_8 were set for, as preset_live names it. Any other preset starts at its own defaults.
    s.push_back(text("macro_preset", 1024));
    // D60: how far the named macros drift from those values on the beat grid (0 is off), and how often.
    s.push_back(real("macro_drift", 0.0, 0.0, 1.0));
    s.push_back(choice("macro_drift_every", {"beat", "bar", "4bars"}, "bar"));
    s.push_back(real("look_hue", 0.0, -180.0, 180.0));
    s.push_back(real("look_sat", 1.0, 0.0, 2.0));
    s.push_back(real("look_bright", 1.0, 0.0, 2.0));
    s.push_back(real("look_speed", 1.0, 0.0, 4.0));
    s.push_back(real("look_zoom", 0.0, -1.0, 1.0));
    s.push_back(real("look_rotation", 0.0, -1.0, 1.0));
    s.push_back(real("look_trails", 0.0, 0.0, 1.0));
    s.push_back(real("look_pixelate", 0.0, 0.0, 1.0));
    s.push_back(real("look_glow", 0.0, 0.0, 1.0));
    s.push_back(real("look_blur", 0.0, 0.0, 1.0));
    s.push_back(real("look_rgbsplit", 0.0, 0.0, 1.0));
    s.push_back(choice("look_mirror", {"off", "left_right", "top_bottom", "quad"}, "off"));
    s.push_back(integer("look_kaleido", 0, 0, 12, 3));
    s.push_back(real("fade", 1.0, 0.0, 1.0));
    s.push_back(choice("fade_mode", {"alpha", "black"}, "alpha")); // D44: what is below shows through, or not

    // Texture input
    s.push_back(text("texture_source_uuid", 256));

    // Where the source was when it was saved (docs/05 save/load). Bundle-relative IDs, never absolute machine paths.
    s.push_back(text("preset_live", 1024));
    s.push_back(text("preset_cue", 1024));
    // What preset_cue is (core::SavedCue). "unset": saved before this key existed.
    s.push_back(choice("preset_cue_kind", {"unset", "cue", "auto", "parked"}, "unset"));
    return s;
  }();
  return table;
}

bool finite(double v) { return std::isfinite(v); }

bool plainText(const std::string& s, std::size_t maxLen) {
  if (s.size() > maxLen) {
    return false;
  }
  return std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; });
}

bool tokenOk(const std::string& s) {
  return !s.empty() && s.size() <= 32 &&
         std::all_of(s.begin(), s.end(), [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

/// An integral number from either numeric representation, or nullopt when it is not one.
std::optional<std::int64_t> asInteger(const SettingValue& v) {
  if (const auto* i = std::get_if<std::int64_t>(&v)) {
    return *i;
  }
  if (const auto* d = std::get_if<double>(&v)) {
    if (finite(*d) && std::floor(*d) == *d && std::fabs(*d) < 9.0e15) {
      return static_cast<std::int64_t>(*d);
    }
  }
  return std::nullopt;
}

std::optional<double> asNumber(const SettingValue& v) {
  if (const auto* i = std::get_if<std::int64_t>(&v)) {
    return static_cast<double>(*i);
  }
  if (const auto* d = std::get_if<double>(&v)) {
    return *d;
  }
  return std::nullopt;
}

std::string detailFor(const Spec& spec) {
  switch (spec.type) {
  case Type::Bool:
    return "expected true or false";
  case Type::Int:
  case Type::Float:
    return "expected a number from " + std::to_string(spec.min) + " to " + std::to_string(spec.max);
  case Type::Text:
    return "expected text";
  case Type::Enum: {
    std::string out = "expected one of:";
    for (const auto& n : spec.names) {
      out += ' ';
      out += n;
    }
    return out;
  }
  case Type::Quality:
    return "expected \"auto\" or 25 to 100";
  }
  return {};
}

/// Returns the value to use; appends an issue and returns the default when `value` is not legal.
SettingValue validate(const Spec& spec, const SettingValue& value, std::vector<Issue>& issues) {
  const auto reject = [&](IssueKind kind) {
    issues.push_back({std::string(spec.name), kind, detailFor(spec)});
    return spec.def;
  };
  switch (spec.type) {
  case Type::Bool:
    if (const auto* b = std::get_if<bool>(&value)) {
      return *b;
    }
    return reject(IssueKind::WrongType);
  case Type::Int: {
    const auto n = asInteger(value);
    if (!n) {
      return reject(std::holds_alternative<std::int64_t>(value) || std::holds_alternative<double>(value)
                        ? IssueKind::OutOfRange
                        : IssueKind::WrongType);
    }
    if (static_cast<double>(*n) < spec.min || static_cast<double>(*n) > spec.max) {
      return reject(IssueKind::OutOfRange);
    }
    if (*n != 0 && spec.zeroOr != 0 && *n < spec.zeroOr) {
      return reject(IssueKind::OutOfRange);
    }
    return *n;
  }
  case Type::Float: {
    const auto n = asNumber(value);
    if (!n) {
      return reject(IssueKind::WrongType);
    }
    if (!finite(*n) || *n < spec.min || *n > spec.max) {
      return reject(IssueKind::OutOfRange);
    }
    return *n;
  }
  case Type::Text: {
    const auto* s = std::get_if<std::string>(&value);
    if (s == nullptr) {
      return reject(IssueKind::WrongType);
    }
    if (spec.token ? !tokenOk(*s) : !plainText(*s, spec.maxLen)) {
      return reject(IssueKind::BadText);
    }
    return *s;
  }
  case Type::Enum: {
    const auto* s = std::get_if<std::string>(&value);
    if (s == nullptr) {
      return reject(IssueKind::WrongType);
    }
    if (std::find(spec.names.begin(), spec.names.end(), *s) == spec.names.end()) {
      return reject(IssueKind::UnknownEnum);
    }
    return *s;
  }
  case Type::Quality: {
    if (const auto* s = std::get_if<std::string>(&value)) {
      if (*s == "auto") {
        return *s;
      }
      return reject(IssueKind::UnknownEnum);
    }
    const auto n = asInteger(value);
    if (!n) {
      return reject(IssueKind::WrongType);
    }
    if (*n < 25 || *n > 100) {
      return reject(IssueKind::OutOfRange);
    }
    return *n;
  }
  }
  return spec.def;
}

const Spec* findSpec(std::string_view name) {
  for (const auto& s : specs()) {
    if (s.name == name) {
      return &s;
    }
  }
  return nullptr;
}

/// Upgrades `document` in place from `from` to the current version. One step per version;
/// add a case when kSettingsVersion grows. v0 was "no settings at all", so there is nothing to rename.
void migrate(SettingsMap& document, std::int64_t from) {
  (void)document;
  for (std::int64_t v = from; v < kSettingsVersion; ++v) {
    switch (v) {
    case 0: // v0 -> v1: an empty document gains every default through validation; nothing to move.
      break;
    case 1: // v1 -> v2: adds delivery_slack_frames. A v1 document gets its default, 1 (D16).
      break;
    default:
      break;
    }
  }
}

} // namespace

bool Settings::boolean(std::string_view key) const {
  const auto it = values.find(key);
  if (it != values.end()) {
    if (const auto* b = std::get_if<bool>(&it->second)) {
      return *b;
    }
  }
  return false;
}

std::int64_t Settings::integer(std::string_view key) const {
  const auto it = values.find(key);
  if (it != values.end()) {
    if (const auto* i = std::get_if<std::int64_t>(&it->second)) {
      return *i;
    }
  }
  return 0;
}

double Settings::number(std::string_view key) const {
  const auto it = values.find(key);
  if (it != values.end()) {
    if (const auto n = asNumber(it->second)) {
      return *n;
    }
  }
  return 0.0;
}

const std::string& Settings::text(std::string_view key) const {
  static const std::string empty;
  const auto it = values.find(key);
  if (it != values.end()) {
    if (const auto* s = std::get_if<std::string>(&it->second)) {
      return *s;
    }
  }
  return empty;
}

const std::vector<KeyInfo>& knownKeys() {
  static const std::vector<KeyInfo> keys = [] {
    std::vector<KeyInfo> out;
    for (const auto& s : specs()) {
      out.push_back({s.name, s.type});
    }
    return out;
  }();
  return keys;
}

Settings defaultSettings() {
  Settings out;
  for (const auto& spec : specs()) {
    out.values.emplace(std::string(spec.name), spec.def);
  }
  return out;
}

LoadResult loadSettings(const SettingsMap& input) {
  LoadResult result;
  SettingsMap document = input;

  // Which version wrote this?
  std::int64_t version = 0;
  if (const auto it = document.find("settings_version"); it != document.end()) {
    const auto n = asInteger(it->second);
    if (n && *n >= 0 && *n <= std::numeric_limits<std::int32_t>::max()) {
      version = *n;
    } else {
      result.issues.push_back({"settings_version", n ? IssueKind::OutOfRange : IssueKind::WrongType,
                               "expected a whole number, 0 or more; treating the document as version 0"});
    }
  }
  result.sourceVersion = version;

  if (version > kSettingsVersion) {
    result.issues.push_back({"settings_version", IssueKind::NewerVersion,
                             "written by a newer MilkDOBS (version " + std::to_string(version) +
                                 "); known keys are read, the rest is kept"});
  } else if (version < kSettingsVersion) {
    migrate(document, version);
    result.migrated = true;
    result.issues.push_back({"settings_version", IssueKind::Migrated,
                             "upgraded from version " + std::to_string(version) + " to " + std::to_string(kSettingsVersion)});
  }

  for (const auto& spec : specs()) {
    if (spec.name == "settings_version") {
      continue;
    }
    const auto it = document.find(spec.name);
    if (it == document.end()) {
      result.settings.values.emplace(std::string(spec.name), spec.def); // missing is normal, not an issue
      continue;
    }
    result.settings.values.emplace(std::string(spec.name), validate(spec, it->second, result.issues));
  }
  // Never claim an older version than the document had: a newer build must still recognise it.
  result.settings.values["settings_version"] = std::max(version, kSettingsVersion);

  for (const auto& [key, value] : document) {
    if (findSpec(key) == nullptr) {
      result.extras.emplace(key, value);
    }
  }
  return result;
}

SettingsMap toMap(const Settings& settings) { return settings.values; }

SettingsMap toMap(const LoadResult& loaded) {
  SettingsMap out = loaded.extras;
  for (const auto& [key, value] : loaded.settings.values) {
    out[key] = value; // known keys always win over an extra of the same name (cannot happen, but cheap to be sure)
  }
  return out;
}

// --- JSON ----------------------------------------------------------------------

namespace {

class Parser {
public:
  Parser(std::string_view text, const JsonLimits& limits) : s_(text), limits_(limits) {}

  std::optional<SettingsMap> parseDocument() {
    if (s_.size() > limits_.maxBytes) {
      return std::nullopt;
    }
    skipSpace();
    SettingsMap out;
    if (!parseObject(out)) {
      return std::nullopt;
    }
    skipSpace();
    if (i_ != s_.size()) {
      return std::nullopt; // trailing garbage
    }
    return out;
  }

private:
  void skipSpace() {
    while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
      ++i_;
    }
  }
  bool eat(char c) {
    if (i_ < s_.size() && s_[i_] == c) {
      ++i_;
      return true;
    }
    return false;
  }

  bool parseObject(SettingsMap& out) {
    if (!eat('{')) {
      return false;
    }
    skipSpace();
    if (eat('}')) {
      return true;
    }
    while (true) {
      skipSpace();
      std::string key;
      if (!parseString(key)) {
        return false;
      }
      skipSpace();
      if (!eat(':')) {
        return false;
      }
      skipSpace();
      SettingValue value;
      bool keep = false;
      if (!parseValue(value, keep, 1)) {
        return false;
      }
      if (keep) {
        if (out.size() >= limits_.maxKeys && out.find(key) == out.end()) {
          return false;
        }
        out[std::move(key)] = std::move(value); // a repeated key: the last one wins
      }
      skipSpace();
      if (eat(',')) {
        continue;
      }
      return eat('}');
    }
  }

  /// `keep` is false for nested objects and arrays, which are skipped.
  bool parseValue(SettingValue& out, bool& keep, int depth) {
    if (i_ >= s_.size()) {
      return false;
    }
    const char c = s_[i_];
    keep = true;
    if (c == '"') {
      std::string text;
      if (!parseString(text)) {
        return false;
      }
      out = std::move(text);
      return true;
    }
    if (c == '{' || c == '[') {
      keep = false;
      return skipNested(depth);
    }
    if (literal("true")) {
      out = true;
      return true;
    }
    if (literal("false")) {
      out = false;
      return true;
    }
    if (literal("null")) {
      out = std::monostate{};
      return true;
    }
    return parseNumber(out);
  }

  bool literal(std::string_view word) {
    if (s_.substr(i_, word.size()) == word) {
      i_ += word.size();
      return true;
    }
    return false;
  }

  bool parseNumber(SettingValue& out) {
    const std::size_t start = i_;
    bool integral = true;
    eat('-');
    if (eat('0')) {
      // a leading zero may not be followed by more digits
    } else if (i_ < s_.size() && s_[i_] >= '1' && s_[i_] <= '9') {
      while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
        ++i_;
      }
    } else {
      return false;
    }
    if (eat('.')) {
      integral = false;
      const std::size_t digits = i_;
      while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
        ++i_;
      }
      if (i_ == digits) {
        return false;
      }
    }
    if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
      integral = false;
      ++i_;
      if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) {
        ++i_;
      }
      const std::size_t digits = i_;
      while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
        ++i_;
      }
      if (i_ == digits) {
        return false;
      }
    }
    const char* first = s_.data() + start;
    const char* last = s_.data() + i_;
    if (integral) {
      std::int64_t n = 0;
      const auto r = std::from_chars(first, last, n);
      if (r.ec == std::errc{} && r.ptr == last) {
        out = n;
        return true;
      }
    }
    const auto d = detail::parseDouble({first, static_cast<std::size_t>(last - first)});
    if (!d) {
      return false; // too large for a double: not a usable setting
    }
    out = *d;
    return true;
  }

  static void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  bool hex4(std::uint32_t& out) {
    if (i_ + 4 > s_.size()) {
      return false;
    }
    std::uint32_t v = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s_[i_ + static_cast<std::size_t>(k)];
      v <<= 4;
      if (c >= '0' && c <= '9') {
        v |= static_cast<std::uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        v |= static_cast<std::uint32_t>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        v |= static_cast<std::uint32_t>(c - 'A' + 10);
      } else {
        return false;
      }
    }
    i_ += 4;
    out = v;
    return true;
  }

  bool parseString(std::string& out) {
    if (!eat('"')) {
      return false;
    }
    while (true) {
      if (i_ >= s_.size() || out.size() > limits_.maxStringBytes) {
        return false;
      }
      const auto c = static_cast<unsigned char>(s_[i_++]);
      if (c == '"') {
        return true;
      }
      if (c < 0x20) {
        return false; // JSON forbids raw control characters
      }
      if (c != '\\') {
        out += static_cast<char>(c);
        continue;
      }
      if (i_ >= s_.size()) {
        return false;
      }
      const char e = s_[i_++];
      switch (e) {
      case '"':
        out += '"';
        break;
      case '\\':
        out += '\\';
        break;
      case '/':
        out += '/';
        break;
      case 'b':
        out += '\b';
        break;
      case 'f':
        out += '\f';
        break;
      case 'n':
        out += '\n';
        break;
      case 'r':
        out += '\r';
        break;
      case 't':
        out += '\t';
        break;
      case 'u': {
        std::uint32_t cp = 0;
        if (!hex4(cp)) {
          return false;
        }
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          std::uint32_t low = 0;
          if (!(eat('\\') && eat('u') && hex4(low)) || low < 0xDC00 || low > 0xDFFF) {
            return false;
          }
          cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return false; // a lone low surrogate
        }
        appendUtf8(out, cp);
        break;
      }
      default:
        return false;
      }
    }
  }

  bool skipNested(int depth) {
    if (depth > limits_.maxDepth) {
      return false;
    }
    const char open = s_[i_++];
    const char close = open == '{' ? '}' : ']';
    skipSpace();
    if (eat(close)) {
      return true;
    }
    while (true) {
      skipSpace();
      if (open == '{') {
        std::string key;
        if (!parseString(key)) {
          return false;
        }
        skipSpace();
        if (!eat(':')) {
          return false;
        }
        skipSpace();
      }
      SettingValue ignored;
      bool keep = false;
      if (!parseValue(ignored, keep, depth + 1)) {
        return false;
      }
      skipSpace();
      if (eat(',')) {
        continue;
      }
      return eat(close);
    }
  }

  std::string_view s_;
  JsonLimits limits_;
  std::size_t i_ = 0;
};

void appendEscaped(std::string& out, const std::string& s) {
  out += '"';
  for (const unsigned char c : s) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        static const char* hex = "0123456789abcdef";
        out += "\\u00";
        out += hex[c >> 4];
        out += hex[c & 0xF];
      } else {
        out += static_cast<char>(c);
      }
    }
  }
  out += '"';
}

} // namespace

std::optional<SettingsMap> parseJsonObject(std::string_view json, const JsonLimits& limits) noexcept {
  try {
    Parser parser(json, limits);
    return parser.parseDocument();
  } catch (...) {
    return std::nullopt; // out of memory or similar: treat as unreadable
  }
}

std::string toJson(const SettingsMap& map) {
  std::string out = "{";
  bool first = true;
  for (const auto& [key, value] : map) {
    if (!first) {
      out += ',';
    }
    first = false;
    appendEscaped(out, key);
    out += ':';
    if (const auto* b = std::get_if<bool>(&value)) {
      out += *b ? "true" : "false";
    } else if (const auto* i = std::get_if<std::int64_t>(&value)) {
      out += std::to_string(*i);
    } else if (const auto* d = std::get_if<double>(&value)) {
      if (!finite(*d)) {
        out += "null";
      } else {
        char buffer[64];
        const auto r = std::to_chars(buffer, buffer + sizeof(buffer), *d);
        std::string number(buffer, r.ptr);
        // Keep it a double on the way back: "2" would parse as an integer.
        if (number.find_first_of(".eE") == std::string::npos) {
          number += ".0";
        }
        out += number;
      }
    } else if (const auto* s = std::get_if<std::string>(&value)) {
      appendEscaped(out, *s);
    } else {
      out += "null";
    }
  }
  out += '}';
  return out;
}

} // namespace milkdobs::core
