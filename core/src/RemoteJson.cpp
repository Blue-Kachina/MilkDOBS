// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/RemoteJson.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <utility>

#include "ParseDouble.h"
#include "milkdobs/core/PresetMetadata.h"
#include "milkdobs/core/RackModel.h"
#include "milkdobs/core/SettingsSchema.h"
#include "milkdobs/core/StripDirector.h"

namespace milkdobs::core {

// --- JsonValue
// ---------------------------------------------------------------------------------------------------

std::optional<double> JsonValue::number() const noexcept {
  if (const auto* i = std::get_if<std::int64_t>(&data)) {
    return static_cast<double>(*i);
  }
  if (const auto* d = std::get_if<double>(&data)) {
    return *d;
  }
  return std::nullopt;
}

std::optional<std::int64_t> JsonValue::integer() const noexcept {
  if (const auto* i = std::get_if<std::int64_t>(&data)) {
    return *i;
  }
  if (const auto* d = std::get_if<double>(&data)) {
    if (std::isfinite(*d) && std::floor(*d) == *d && std::fabs(*d) < 9.0e15) {
      return static_cast<std::int64_t>(*d);
    }
  }
  return std::nullopt;
}

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
  if (const Object* members = object()) {
    for (const auto& member : *members) {
      if (member.key == key) {
        return &member.value;
      }
    }
  }
  return nullptr;
}

namespace {

constexpr int kMaxJsonDepth = 8;

class JsonReader {
public:
  explicit JsonReader(std::string_view text) : s_(text) {}

  bool document(JsonValue& out) {
    if (!value(out, 0)) {
      return false;
    }
    space();
    return at_ == s_.size();
  }

private:
  void space() {
    while (at_ < s_.size() &&
           (s_[at_] == ' ' || s_[at_] == '\t' || s_[at_] == '\r' || s_[at_] == '\n')) {
      ++at_;
    }
  }
  bool eat(char c) {
    space();
    if (at_ < s_.size() && s_[at_] == c) {
      ++at_;
      return true;
    }
    return false;
  }
  bool word(std::string_view w) {
    if (s_.substr(at_, w.size()) != w) {
      return false;
    }
    at_ += w.size();
    return true;
  }
  bool hex4(std::uint32_t& out) {
    if (at_ + 4 > s_.size()) {
      return false;
    }
    const auto r = std::from_chars(s_.data() + at_, s_.data() + at_ + 4, out, 16);
    if (r.ec != std::errc{} || r.ptr != s_.data() + at_ + 4) {
      return false;
    }
    at_ += 4;
    return true;
  }
  static void utf8(std::string& out, std::uint32_t c) {
    if (c < 0x80U) {
      out += static_cast<char>(c);
    } else if (c < 0x800U) {
      out += static_cast<char>(0xC0U | (c >> 6U));
      out += static_cast<char>(0x80U | (c & 0x3FU));
    } else if (c < 0x10000U) {
      out += static_cast<char>(0xE0U | (c >> 12U));
      out += static_cast<char>(0x80U | ((c >> 6U) & 0x3FU));
      out += static_cast<char>(0x80U | (c & 0x3FU));
    } else {
      out += static_cast<char>(0xF0U | (c >> 18U));
      out += static_cast<char>(0x80U | ((c >> 12U) & 0x3FU));
      out += static_cast<char>(0x80U | ((c >> 6U) & 0x3FU));
      out += static_cast<char>(0x80U | (c & 0x3FU));
    }
  }
  bool string(std::string& out) {
    if (!eat('"')) {
      return false;
    }
    while (at_ < s_.size()) {
      const char c = s_[at_++];
      if (c == '"') {
        return true;
      }
      if (static_cast<unsigned char>(c) < 0x20U) {
        return false;
      }
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at_ >= s_.size()) {
        return false;
      }
      switch (const char e = s_[at_++]; e) {
        case '"':
        case '\\':
        case '/':
          out += e;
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
          std::uint32_t code = 0;
          if (!hex4(code)) {
            return false;
          }
          if (code >= 0xD800U && code < 0xDC00U) {
            std::uint32_t low = 0;
            if (!word("\\u") || !hex4(low) || low < 0xDC00U || low > 0xDFFFU) {
              return false;
            }
            code = 0x10000U + ((code - 0xD800U) << 10U) + (low - 0xDC00U);
          } else if (code >= 0xDC00U && code <= 0xDFFFU) {
            return false;
          }
          utf8(out, code);
          break;
        }
        default:
          return false;
      }
    }
    return false;
  }
  bool number(JsonValue& out) {
    const std::size_t start = at_;
    bool real = false;
    while (at_ < s_.size()) {
      const char c = s_[at_];
      if (c == '.' || c == 'e' || c == 'E' || c == '+') {
        real = true;
      } else if (c != '-' && (c < '0' || c > '9')) {
        break;
      }
      ++at_;
    }
    const char* first = s_.data() + start;
    const char* last = s_.data() + at_;
    if (first == last || (*first != '-' && (*first < '0' || *first > '9'))) {
      return false;
    }
    if (!real) {
      std::int64_t i = 0;
      const auto r = std::from_chars(first, last, i);
      if (r.ec == std::errc{} && r.ptr == last) {
        out.data = i;
        return true;
      }
    }
    const auto d = detail::parseDouble({first, static_cast<std::size_t>(last - first)});
    if (!d) {
      return false;
    }
    out.data = *d;
    return true;
  }
  bool value(JsonValue& out, int depth) {
    space();
    if (at_ >= s_.size()) {
      return false;
    }
    if (s_[at_] == '"') {
      std::string text;
      if (!string(text)) {
        return false;
      }
      out.data = std::move(text);
      return true;
    }
    if (s_[at_] == '{') {
      ++at_;
      if (depth >= kMaxJsonDepth) {
        return false;
      }
      JsonValue::Object members;
      if (!eat('}')) {
        do {
          JsonMember member;
          if (!string(member.key) || !eat(':') || !value(member.value, depth + 1)) {
            return false;
          }
          members.push_back(std::move(member));
        } while (eat(','));
        if (!eat('}')) {
          return false;
        }
      }
      out.data = std::move(members);
      return true;
    }
    if (s_[at_] == '[') {
      ++at_;
      if (depth >= kMaxJsonDepth) {
        return false;
      }
      JsonValue::Array items;
      if (!eat(']')) {
        do {
          JsonValue item;
          if (!value(item, depth + 1)) {
            return false;
          }
          items.push_back(std::move(item));
        } while (eat(','));
        if (!eat(']')) {
          return false;
        }
      }
      out.data = std::move(items);
      return true;
    }
    if (word("true")) {
      out.data = true;
      return true;
    }
    if (word("false")) {
      out.data = false;
      return true;
    }
    if (word("null")) {
      out.data = nullptr;
      return true;
    }
    return number(out);
  }

  std::string_view s_;
  std::size_t at_ = 0;
};

/// The length of the well-formed UTF-8 sequence at `at`, or 0. A file name need not be UTF-8, and
/// one stray byte would make obs_data refuse the whole reply.
std::size_t utf8Length(std::string_view text, std::size_t at) {
  const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
  const unsigned char first = byte(at);
  const std::size_t n = first < 0x80U                      ? 1U
                        : first >= 0xC2U && first <= 0xDFU ? 2U
                        : first >= 0xE0U && first <= 0xEFU ? 3U
                        : first >= 0xF0U && first <= 0xF4U ? 4U
                                                           : 0U;
  if (n == 0 || at + n > text.size()) {
    return 0;
  }
  for (std::size_t i = 1; i < n; ++i) {
    if ((byte(at + i) & 0xC0U) != 0x80U) {
      return 0;
    }
  }
  const unsigned char second = n > 1 ? byte(at + 1) : 0;
  const bool overlongOrSurrogate =
      (first == 0xE0U && second < 0xA0U) || (first == 0xEDU && second > 0x9FU) ||
      (first == 0xF0U && second < 0x90U) || (first == 0xF4U && second > 0x8FU);
  return overlongOrSurrogate ? 0 : n;
}

void appendText(std::string& out, std::string_view text) {
  out += '"';
  for (std::size_t at = 0; at < text.size(); ++at) {
    const char c = text[at];
    if (static_cast<unsigned char>(c) >= 0x80U) {
      if (const std::size_t n = utf8Length(text, at); n != 0) {
        out += text.substr(at, n);
        at += n - 1;
      } else {
        out += "\xEF\xBF\xBD"; // U+FFFD
      }
      continue;
    }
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
        if (static_cast<unsigned char>(c) < 0x20U) {
          char buffer[8];
          std::snprintf(buffer,
                        sizeof(buffer),
                        "\\u%04x",
                        static_cast<unsigned>(static_cast<unsigned char>(c)));
          out += buffer;
        } else {
          out += c;
        }
    }
  }
  out += '"';
}

std::string shortest(double value) {
  char buffer[64];
  const auto r = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return {buffer, r.ptr};
}

void append(std::string& out, const JsonValue& value) {
  if (const bool* b = value.boolean()) {
    out += *b ? "true" : "false";
  } else if (const auto* i = std::get_if<std::int64_t>(&value.data)) {
    out += std::to_string(*i);
  } else if (const auto* d = std::get_if<double>(&value.data)) {
    if (!std::isfinite(*d)) {
      out += '0'; // never null: obs_data would drop the key
    } else {
      std::string number = shortest(*d);
      if (number.find_first_of(".eE") == std::string::npos) {
        number += ".0"; // stays a double in obs_data
      }
      out += number;
    }
  } else if (const std::string* s = value.text()) {
    appendText(out, *s);
  } else if (const auto* items = value.array()) {
    out += '[';
    for (std::size_t n = 0; n < items->size(); ++n) {
      out += n == 0 ? "" : ",";
      append(out, (*items)[n]);
    }
    out += ']';
  } else if (const auto* members = value.object()) {
    out += '{';
    for (std::size_t n = 0; n < members->size(); ++n) {
      out += n == 0 ? "" : ",";
      appendText(out, (*members)[n].key);
      out += ':';
      append(out, (*members)[n].value);
    }
    out += '}';
  } else {
    out += "null";
  }
}

// --- Building replies
// --------------------------------------------------------------------------------------------

using Object = JsonValue::Object;

void add(Object& out, std::string_view key, bool value) {
  out.push_back({std::string(key), JsonValue{value}});
}
void add(Object& out, std::string_view key, std::int64_t value) {
  out.push_back({std::string(key), JsonValue{value}});
}
void add(Object& out, std::string_view key, double value) {
  out.push_back({std::string(key), JsonValue{value}});
}
void add(Object& out, std::string_view key, std::string_view value) {
  out.push_back({std::string(key), JsonValue{std::string(value)}});
}
void add(Object& out, std::string_view key, const char* value) {
  add(out, key, std::string_view(value));
}
void add(Object& out, std::string_view key, const std::string& value) {
  add(out, key, std::string_view(value));
}
void add(Object& out, std::string_view key, Object value) {
  out.push_back({std::string(key), JsonValue{std::move(value)}});
}
void add(Object& out, std::string_view key, JsonValue::Array value) {
  out.push_back({std::string(key), JsonValue{std::move(value)}});
}
template<typename T> void addInt(Object& out, std::string_view key, T value) {
  add(out, key, static_cast<std::int64_t>(value));
}

struct Error {
  std::string reason;
  std::string detail;
};

Object accepted() {
  Object out;
  add(out, "result", "accepted");
  return out;
}

Object rejected(const Error& error) {
  Object out;
  add(out, "result", "rejected");
  add(out, "reason", error.reason);
  if (!error.detail.empty()) {
    add(out, "detail", error.detail);
  }
  return out;
}

Error invalidArgs(std::string detail) {
  return {"invalid_args", std::move(detail)};
}
Error invalidTarget(std::string detail) {
  return {"invalid_target", std::move(detail)};
}

/// The first key of `object` that is not in `known`, or "".
std::string unknownKey(const JsonValue& object, std::initializer_list<std::string_view> known) {
  if (const auto* members = object.object()) {
    for (const auto& member : *members) {
      if (std::find(known.begin(), known.end(), member.key) == known.end()) {
        return member.key;
      }
    }
  }
  return {};
}

/// A string without control characters and of a sane length, or nothing.
std::optional<std::string> cleanText(const JsonValue& value, std::size_t maxLength) {
  const std::string* s = value.text();
  if (s == nullptr || s->size() > maxLength ||
      std::any_of(s->begin(), s->end(), [](unsigned char c) { return c < 0x20U || c == 0x7FU; })) {
    return std::nullopt;
  }
  return *s;
}

/// ["a"], [{"<member>": "a"}] or "a,b".
std::optional<std::vector<std::string>> textList(const JsonValue& value, std::string_view member) {
  std::vector<std::string> out;
  if (const std::string* joined = value.text()) {
    std::size_t start = 0;
    while (start <= joined->size()) {
      const std::size_t comma = std::min(joined->find(',', start), joined->size());
      std::string part = joined->substr(start, comma - start);
      const std::size_t first = part.find_first_not_of(' ');
      if (first != std::string::npos) {
        out.push_back(part.substr(first, part.find_last_not_of(' ') - first + 1));
      }
      start = comma + 1;
    }
    return out;
  }
  const auto* items = value.array();
  if (items == nullptr) {
    return std::nullopt;
  }
  for (const auto& item : *items) {
    const JsonValue* v = item.object() != nullptr ? item.find(member) : &item;
    const std::string* s = v != nullptr ? v->text() : nullptr;
    if (s == nullptr) {
      return std::nullopt;
    }
    out.push_back(*s);
  }
  return out;
}

const StripInfo* atPosition(const std::vector<StripInfo>& strips, std::int64_t position) {
  for (const auto& strip : strips) {
    if (static_cast<std::int64_t>(strip.position) == position) {
      return &strip;
    }
  }
  return nullptr;
}

std::variant<Target, Error> parseTarget(const JsonValue& value,
                                        const std::vector<StripInfo>& strips) {
  std::string key;
  const JsonValue* v = nullptr;
  if (const std::string* word = value.text()) { // "all", "master", "leader"
    key = *word;
  } else if (const auto* members = value.object(); members != nullptr && members->size() == 1) {
    key = members->front().key;
    v = &members->front().value;
  } else {
    return invalidTarget(
        "target needs exactly one of uuid, uuids, position, link, all, master, leader");
  }
  const bool flag = v == nullptr || (v->boolean() != nullptr && *v->boolean());
  if (key == "all" || key == "master" || key == "leader") {
    if (!flag) {
      return invalidTarget(key + " must be true");
    }
    return key == "all"      ? Target{TargetAll{}}
           : key == "master" ? Target{TargetMaster{}}
                             : Target{TargetLeader{}};
  }
  if (v == nullptr) {
    return invalidTarget("unknown target \"" + key.substr(0, 32) + "\"");
  }
  if (key == "uuid") {
    const auto id = cleanText(*v, 64);
    if (!id || id->empty()) {
      return invalidTarget("uuid must be a source UUID");
    }
    return Target{TargetStrip{*id}};
  }
  if (key == "uuids") {
    auto ids = textList(*v, "uuid");
    if (!ids || ids->empty()) {
      return invalidTarget(
          "uuids needs [{\"uuid\":…}] or \"a,b\": obs-websocket drops an array of strings");
    }
    return Target{TargetStrips{std::move(*ids)}};
  }
  if (key == "position" || key == "link") {
    const auto n = v->integer();
    if (!n || *n < 1 || *n > std::numeric_limits<std::int32_t>::max()) {
      return invalidTarget(key + " must be a whole number from 1");
    }
    if (key == "link") {
      return Target{TargetLink{static_cast<std::uint32_t>(*n)}};
    }
    if (const StripInfo* strip = atPosition(strips, *n)) {
      return Target{TargetStrip{strip->id}};
    }
    return Error{"unknown_strip", "no strip at position " + std::to_string(*n)};
  }
  return invalidTarget("unknown target \"" + key.substr(0, 32) + "\"");
}

/// `set <key> <value>`: the key must be one the source has, and the value one its schema accepts.
std::optional<Error> readSetting(const JsonValue& args, Args& out) {
  const JsonValue* k = args.find("key");
  const JsonValue* v = args.find("value");
  const auto key = k != nullptr ? cleanText(*k, 64) : std::nullopt;
  if (!key || v == nullptr) {
    return invalidArgs("set needs \"key\" and \"value\"");
  }
  using Type = KeyInfo::Type;
  const auto& keys = knownKeys();
  const auto info =
      std::find_if(keys.begin(), keys.end(), [&](const KeyInfo& i) { return i.name == *key; });
  if (info == keys.end() || *key == "settings_version") {
    return invalidArgs("unknown setting \"" + *key + "\"");
  }
  SettingValue typed;
  if (const bool* b = v->boolean()) {
    typed = *b;
    out.value = *b ? "true" : "false";
    out.number = *b ? 1.0 : 0.0;
  } else if (const auto* i = std::get_if<std::int64_t>(&v->data)) {
    typed = *i;
    out.value = std::to_string(*i);
    out.number = static_cast<double>(*i);
  } else if (const auto* d = std::get_if<double>(&v->data)) {
    typed = *d;
    out.value = shortest(*d);
    out.number = *d;
  } else if (const auto s = cleanText(*v, 1024)) {
    typed = *s;
    out.value = *s;
    const auto parsed = detail::parseDouble(*s);
    const bool numeric = parsed.has_value();
    const double number = parsed.value_or(0.0);
    out.number = number;
    // Text from a client that can only send strings: "0.5" for a number, "true" for a switch.
    const Type type = info->type;
    if (numeric && (type == Type::Int || type == Type::Float || type == Type::Quality)) {
      typed = number;
    } else if (type == Type::Bool && (*s == "true" || *s == "on" || *s == "1")) {
      typed = true;
    } else if (type == Type::Bool && (*s == "false" || *s == "off" || *s == "0")) {
      typed = false;
    }
  } else {
    return invalidArgs("value must be text, a number or true/false");
  }
  SettingsMap document;
  document.emplace("settings_version", kSettingsVersion);
  document.emplace(*key, typed);
  for (const auto& issue : loadSettings(document).issues) {
    if (issue.key == *key) {
      return invalidArgs(*key + ": " + issue.detail);
    }
  }
  out.text = *key;
  return std::nullopt;
}

/// Fills `out` from the named arguments of `verb` (docs/07's verb table). Ranges are the bus's to
/// check.
std::optional<Error> readArgs(Verb verb, const JsonValue& args, Args& out) {
  const auto text = [&](std::string_view key, std::size_t maxLength) -> std::optional<std::string> {
    const JsonValue* v = args.find(key);
    return v != nullptr ? cleanText(*v, maxLength) : std::nullopt;
  };
  const auto only = [&](std::initializer_list<std::string_view> known) -> std::optional<Error> {
    const std::string extra = unknownKey(args, known);
    if (extra.empty()) {
      return std::nullopt;
    }
    return invalidArgs(std::string(verbName(verb)) + " has no argument \"" + extra.substr(0, 32) +
                       "\"");
  };
  const auto required =
      [&](std::string_view key, std::size_t maxLength, std::string& into) -> std::optional<Error> {
    if (auto error = only({key})) {
      return error;
    }
    const auto v = text(key, maxLength);
    if (!v || v->empty()) {
      return invalidArgs(std::string(verbName(verb)) + " needs \"" + std::string(key) +
                         "\" (text)");
    }
    into = *v;
    return std::nullopt;
  };
  const auto numeric = [&](std::string_view key) -> std::optional<Error> {
    if (auto error = only({key})) {
      return error;
    }
    const JsonValue* v = args.find(key);
    const auto n = v != nullptr ? v->number() : std::nullopt;
    if (!n) {
      return invalidArgs(std::string(verbName(verb)) + " needs \"" + std::string(key) +
                         "\" (a number)");
    }
    out.number = *n;
    return std::nullopt;
  };

  /// rate, tag, favourite: one preset by name instead of the live ones.
  const auto namesPreset = [&](std::string& into) -> std::optional<Error> {
    if (args.find("preset") == nullptr) {
      return std::nullopt;
    }
    const auto preset = text("preset", 1024);
    if (!preset || preset->empty()) {
      return invalidArgs("preset must be text; leave it out for the live preset");
    }
    into = *preset;
    return std::nullopt;
  };

  switch (verb) {
    case Verb::Cue:
      return required("preset", 1024, out.text);
    case Verb::CueNext:
    case Verb::CuePrev:
    case Verb::CueRandom: {
      if (auto error = only({"tag"})) {
        return error;
      }
      if (args.find("tag") != nullptr) {
        const auto tag = text("tag", 64);
        if (!tag) {
          return invalidArgs("tag must be text");
        }
        out.text = *tag;
      }
      return std::nullopt;
    }
    case Verb::Take:
    case Verb::TakeAll: {
      if (auto error = only({"quantize", "style", "blend"})) {
        return error;
      }
      if (args.find("quantize") != nullptr) {
        const auto name = text("quantize", 16);
        out.quantize = name ? parseQuantize(*name) : std::nullopt;
        if (!out.quantize) {
          return invalidArgs("unknown quantize value");
        }
      }
      if (args.find("style") != nullptr) {
        const auto style = text("style", 16);
        if (!style || (*style != "blend" && *style != "cut")) {
          return invalidArgs("style must be \"blend\" or \"cut\"");
        }
        out.blend = *style == "blend";
      }
      if (const JsonValue* blend = args.find("blend")) {
        if (blend->boolean() == nullptr) {
          return invalidArgs("blend must be true or false");
        }
        out.blend = *blend->boolean();
      }
      return std::nullopt;
    }
    case Verb::Hold:
    case Verb::Shuffle:
    case Verb::IgnoreMaster:
    case Verb::Favourite:
    case Verb::Blackout: {
      if (auto error = verb == Verb::Blackout    ? only({"state", "mode"})
                       : verb == Verb::Favourite ? only({"state", "preset"})
                                                 : only({"state"})) {
        return error;
      }
      out.toggle = Toggle::Toggle;
      if (const JsonValue* state = args.find("state")) {
        const std::string* word = state->text();
        if (const bool* b = state->boolean()) {
          out.toggle = *b ? Toggle::On : Toggle::Off;
        } else if (word != nullptr && (*word == "on" || *word == "off")) {
          out.toggle = *word == "on" ? Toggle::On : Toggle::Off;
        } else if (word == nullptr || *word != "toggle") {
          return invalidArgs("state must be \"on\", \"off\" or \"toggle\"");
        }
      }
      if (args.find("mode") != nullptr) {
        const auto mode = text("mode", 16);
        if (!mode) {
          return invalidArgs("mode must be \"alpha\" or \"black\"");
        }
        out.value = *mode;
      }
      return verb == Verb::Favourite ? namesPreset(out.text) : std::nullopt;
    }
    case Verb::Set:
      if (auto error = only({"key", "value"})) {
        return error;
      }
      return readSetting(args, out);
    case Verb::Rate: {
      if (auto error = only({"rating", "preset"})) {
        return error;
      }
      const JsonValue* rating = args.find("rating");
      const auto stars = rating != nullptr ? rating->number() : std::nullopt;
      if (!stars || std::floor(*stars) != *stars) {
        return invalidArgs("rating must be a whole number from 0 to 5");
      }
      out.number = *stars;
      return namesPreset(out.text);
    }
    case Verb::Tag: {
      if (auto error = only({"op", "tag", "preset"})) {
        return error;
      }
      const auto op = text("op", 8);
      const auto tag = text("tag", 64);
      if (!op || (*op != "add" && *op != "remove") || !tag || tag->empty()) {
        return invalidArgs("tag needs \"op\" (\"add\" or \"remove\") and \"tag\"");
      }
      out.toggle = *op == "add" ? Toggle::On : Toggle::Off;
      out.text = *tag;
      return namesPreset(out.value);
    }
    case Verb::SetLeader:
      return required("leader", 64, out.text);
    case Verb::MasterReach:
      return required("reach", 16, out.text);
    case Verb::MasterSide:
      return required("side", 8, out.text);
    case Verb::Group:
      return required("group", 8, out.text);
    case Verb::Crossfade:
      return numeric("value");
    case Verb::TempoScale:
      return numeric("factor");
    case Verb::Link:
      return numeric("link");
    case Verb::Follow: {
      if (auto error = only({"source", "bars"})) {
        return error;
      }
      const auto source = text("source", 64);
      if (!source || source->empty()) {
        return invalidArgs("follow needs \"source\": a strip's uuid, or \"none\"");
      }
      out.text = *source;
      if (const JsonValue* bars = args.find("bars")) {
        const auto n = bars->number();
        if (!n) {
          return invalidArgs("bars must be a number");
        }
        out.number = *n;
      }
      return std::nullopt;
    }
    case Verb::Cut:
    case Verb::Back:
    case Verb::Cancel:
    case Verb::Tap:
    case Verb::Panic:
      return only({});
  }
  return invalidArgs("unsupported verb");
}

/// The target of a verb that may leave it out, or nothing for one that needs it.
std::optional<Target> defaultTarget(Verb verb) {
  switch (verb) {
    case Verb::MasterReach:
    case Verb::MasterSide:
    case Verb::Crossfade:
    case Verb::SetLeader:
    case Verb::TakeAll:
    case Verb::Panic:
      return Target{TargetAll{}};
    case Verb::Tap:
    case Verb::TempoScale:
      return Target{TargetLeader{}};
    default:
      return std::nullopt;
  }
}

Object resultReply(const Result& result, std::int64_t nowNs) {
  if (result.outcome == Outcome::Rejected) {
    return rejected({std::string(reasonName(result.reason)), {}});
  }
  Object out;
  add(out, "result", result.outcome == Outcome::Queued ? "queued" : "accepted");
  if (result.boundary.valid()) {
    Object boundary;
    addInt(boundary, "id", result.boundary.id);
    add(boundary, "quantize", quantizeName(result.boundary.quantize));
    if (result.boundary.videoNs == std::numeric_limits<std::int64_t>::max()) {
      add(boundary, "on_drop", true); // armed until the Director hears one: no time yet
    } else {
      add(boundary, "video_ns", result.boundary.videoNs);
      add(boundary, "in_ms", static_cast<double>(result.boundary.videoNs - nowNs) / 1.0e6);
    }
    add(out, "boundary", std::move(boundary));
  }
  JsonValue::Array targets;
  for (const auto& id : result.targets) {
    Object target;
    add(target, "uuid", id);
    targets.push_back(JsonValue{std::move(target)});
  }
  add(out, "targets", std::move(targets));
  return out;
}

Object command(const JsonValue& request, RemoteHost& host) {
  if (const std::string extra = unknownKey(request, {"target", "verb", "args", "seq"});
      !extra.empty()) {
    return rejected(invalidArgs("Command has no field \"" + extra.substr(0, 32) + "\""));
  }
  const JsonValue* verbValue = request.find("verb");
  const std::string* name = verbValue != nullptr ? verbValue->text() : nullptr;
  if (name == nullptr) {
    return rejected({"unknown_verb", "Command needs \"verb\""});
  }
  static const JsonValue none{JsonValue::Object{}};
  const JsonValue* args = request.find("args");
  args = args != nullptr ? args : &none;
  if (args->object() == nullptr) {
    return rejected(invalidArgs("args must be an object"));
  }

  if (*name ==
      "subscribe_beats") { // docs/07: not a change to the visuals; one beat stream for every client
    const JsonValue* enabled = args->find("enabled");
    if (!unknownKey(*args, {"enabled"}).empty() ||
        (enabled != nullptr && enabled->boolean() == nullptr)) {
      return rejected(invalidArgs("subscribe_beats takes \"enabled\": true or false"));
    }
    const bool on = enabled == nullptr || *enabled->boolean();
    host.setBeatEvents(on);
    Object out = accepted();
    add(out, "beats", on);
    return out;
  }

  const auto verb = parseVerb(*name);
  if (!verb) {
    return rejected({"unknown_verb", "no verb \"" + name->substr(0, 32) + "\""});
  }
  Command cmd;
  cmd.verb = *verb;
  cmd.origin = Origin::Websocket;
  if (const JsonValue* seq = request.find("seq")) {
    const auto n = seq->integer();
    if (!n || *n < 1) {
      return rejected(invalidArgs("seq must be a whole number from 1"));
    }
    cmd.seq = static_cast<std::uint64_t>(*n);
  }
  const auto fallback = defaultTarget(*verb);
  if (const JsonValue* target = request.find("target")) {
    const auto parsed = parseTarget(*target, host.stripInfos());
    if (const auto* error = std::get_if<Error>(&parsed)) {
      return rejected(*error);
    }
    cmd.target = std::get<Target>(parsed);
  } else if (fallback) {
    cmd.target = *fallback;
  } else if ((*verb == Verb::Favourite || *verb == Verb::Rate || *verb == Verb::Tag) &&
             args->find("preset") != nullptr) {
    cmd.target = TargetAll{}; // a preset by name belongs to no strip
  } else {
    return rejected(invalidTarget(std::string(verbName(*verb)) + " needs a target"));
  }
  if (const auto error = readArgs(*verb, *args, cmd.args)) {
    return rejected(*error);
  }
  return resultReply(host.submit(cmd), host.nowNs());
}

std::string_view tallyName(StripSnapshot::Tally tally) noexcept {
  return tally == StripSnapshot::Tally::Program   ? "program"
         : tally == StripSnapshot::Tally::Preview ? "preview"
                                                  : "none";
}

Object stripObject(const StripView& view) {
  const StripSnapshot& s = view.snapshot;
  Object out;
  add(out, "uuid", view.info.id);
  add(out, "name", view.name);
  addInt(out, "position", view.info.position);
  add(out, "tally", tallyName(view.tally));
  add(out, "status", view.status);
  add(out, "status_text", view.statusText);
  addInt(out, "link", view.info.link);
  add(out, "follow_leader", view.info.followLeader);
  add(out, "live_preset", std::string_view(s.livePreset));
  addInt(out, "rating", s.liveRating);
  add(out, "favourite", s.liveFavourite);
  add(out, "cue_preset", std::string_view(s.cuePreset));
  add(out, "cue_state", cueStateName(s.cueState));
  add(out, "armed", s.armed);
  add(out, "armed_boundary_ns", s.armedBoundaryNs);
  add(out, "mode", autoModeName(static_cast<AutoMode>(s.mode)));
  add(out, "hold", s.hold);
  add(out, "blackout", s.blackout);
  add(out, "shuffle", view.info.shuffle); // the bus's: it resolves the toggle
  add(out, "group", crossfadeGroupName(view.info.group));
  add(out, "ignore_master", view.info.ignoreMaster);
  add(out, "bpm", static_cast<double>(s.bpm));
  add(out, "beat_phase", static_cast<double>(s.beatPhase));
  addInt(out, "bar", s.bar);
  add(out, "audio_level", static_cast<double>(s.audioLevel));
  add(out, "fade", static_cast<double>(s.fade));
  Object macros;
  for (std::size_t i = 0; i < s.macros.size(); ++i) {
    add(macros, "macro_" + std::to_string(i + 1), static_cast<double>(s.macros[i]));
  }
  add(out, "macros", std::move(macros));
  Object filter;
  add(filter, "text", std::string_view(s.filterText));
  add(filter, "show", libraryTabName(static_cast<LibraryTab>(s.filterShow)));
  add(filter, "tag", std::string_view(s.filterTag));
  addInt(filter, "matches", s.matches);
  addInt(filter, "presets", s.presets);
  add(out, "filter", std::move(filter));
  addInt(out, "repeats", s.repeats);
  add(out, "last_load_ms", static_cast<double>(s.lastLoadMs));
  return out;
}

/// {"uuid": …} or {"position": n}.
std::variant<StripInfo, Error> parseStripRef(const JsonValue& request,
                                             const std::vector<StripInfo>& strips) {
  const JsonValue* uuid = request.find("uuid");
  const JsonValue* position = request.find("position");
  if ((uuid == nullptr) == (position == nullptr)) {
    return invalidTarget("give either \"uuid\" or \"position\"");
  }
  if (uuid != nullptr) {
    const std::string* id = uuid->text();
    if (id == nullptr) {
      return invalidTarget("uuid must be text");
    }
    for (const auto& strip : strips) {
      if (strip.id == *id) {
        return strip;
      }
    }
    return Error{"unknown_strip", "no strip with that uuid"};
  }
  const auto n = position->integer();
  if (!n || *n < 1) {
    return invalidTarget("position must be a whole number from 1");
  }
  if (const StripInfo* strip = atPosition(strips, *n)) {
    return *strip;
  }
  return Error{"unknown_strip", "no strip at position " + std::to_string(*n)};
}

Object getStrips(RemoteHost& host) {
  JsonValue::Array strips;
  for (const auto& info : host.stripInfos()) {
    if (const auto view = host.stripView(info)) {
      strips.push_back(JsonValue{stripObject(*view)});
    }
  }
  Object out = accepted();
  add(out, "strips", std::move(strips));
  return out;
}

Object getStrip(const JsonValue& request, RemoteHost& host) {
  if (const std::string extra = unknownKey(request, {"uuid", "position"}); !extra.empty()) {
    return rejected(invalidArgs("GetStrip has no field \"" + extra.substr(0, 32) + "\""));
  }
  const auto ref = parseStripRef(request, host.stripInfos());
  if (const auto* error = std::get_if<Error>(&ref)) {
    return rejected(*error);
  }
  const auto view = host.stripView(std::get<StripInfo>(ref));
  if (!view) {
    return rejected({"unknown_strip", "the strip is gone"});
  }
  Object out = accepted();
  add(out, "strip", stripObject(*view));
  return out;
}

std::string lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  }
  return out;
}

Object listPresets(const JsonValue& request, RemoteHost& host) {
  const std::string extra =
      unknownKey(request, {"query", "tags", "sort", "limit", "offset", "uuid", "position"});
  if (!extra.empty()) {
    return rejected(invalidArgs("ListPresets has no field \"" + extra.substr(0, 32) + "\""));
  }
  std::string query;
  if (const JsonValue* v = request.find("query")) {
    const auto text = cleanText(*v, 256);
    if (!text) {
      return rejected(invalidArgs("query must be text of at most 256 bytes"));
    }
    query = lower(*text);
  }
  std::vector<std::string> tags;
  if (const JsonValue* v = request.find("tags")) {
    const auto list = textList(*v, "tag");
    if (!list) {
      return rejected(invalidArgs("tags must be [{\"tag\":…}] or \"a,b\""));
    }
    for (const auto& tag : *list) {
      for (auto& normalised : PresetMetadata::parseTags(tag)) {
        tags.push_back(std::move(normalised));
      }
    }
  }
  bool byRating = false;
  if (const JsonValue* v = request.find("sort")) {
    const std::string* sort = v->text();
    if (sort == nullptr || (*sort != "name" && *sort != "rating")) {
      return rejected(invalidArgs("sort must be \"name\" or \"rating\""));
    }
    byRating = *sort == "rating";
  }
  std::int64_t limit = 100;
  std::int64_t offset = 0;
  if (const JsonValue* v = request.find("limit")) {
    const auto n = v->integer();
    if (!n || *n < 1 || *n > static_cast<std::int64_t>(kMaxListPresets)) {
      return rejected(invalidArgs("limit must be from 1 to " + std::to_string(kMaxListPresets)));
    }
    limit = *n;
  }
  if (const JsonValue* v = request.find("offset")) {
    const auto n = v->integer();
    if (!n || *n < 0) {
      return rejected(invalidArgs("offset must be 0 or more"));
    }
    offset = *n;
  }
  const std::vector<StripInfo> strips = host.stripInfos();
  StripId owner = strips.empty() ? StripId{} : strips.front().id;
  if (request.find("uuid") != nullptr || request.find("position") != nullptr) {
    const auto ref = parseStripRef(request, strips);
    if (const auto* error = std::get_if<Error>(&ref)) {
      return rejected(*error);
    }
    owner = std::get<StripInfo>(ref).id;
  }

  std::vector<PresetEntry> found;
  if (!owner.empty()) {
    for (auto& entry : host.presets(owner)) {
      const bool text = query.empty() || lower(entry.name).find(query) != std::string::npos ||
                        lower(entry.id).find(query) != std::string::npos;
      PresetInfo info;
      info.tags = entry.tags;
      if (text && PresetMetadata::matchesFilter(info, tags)) {
        found.push_back(std::move(entry));
      }
    }
  }
  std::stable_sort(
      found.begin(), found.end(), [byRating](const PresetEntry& a, const PresetEntry& b) {
        if (byRating && a.rating != b.rating) {
          return a.rating > b.rating;
        }
        const std::string left = lower(a.name);
        const std::string right = lower(b.name);
        return left != right ? left < right : a.id < b.id;
      });

  JsonValue::Array presets;
  for (std::size_t i = static_cast<std::size_t>(offset);
       i < found.size() && presets.size() < static_cast<std::size_t>(limit);
       ++i) {
    const PresetEntry& entry = found[i];
    Object preset;
    add(preset, "id", entry.id);
    add(preset, "name", entry.name);
    addInt(preset, "rating", entry.rating);
    add(preset, "tags", PresetMetadata::joinTags(entry.tags));
    add(preset,
        "lastPrepareMs",
        entry.lastPrepareMs); // the one camelCase name: docs/07 spells it so
    presets.push_back(JsonValue{std::move(preset)});
  }
  Object out = accepted();
  addInt(out, "total", found.size());
  add(out, "offset", offset);
  add(out, "presets", std::move(presets));
  return out;
}

/// The keys GetClock and GetMaster share. Without a beat: valid false and zeros, so a client's keys
/// never vanish.
void addClock(Object& out, const std::string& leader, const std::optional<LeaderBeat>& beat) {
  add(out, "leader", leader);
  add(out, "valid", beat.has_value());
  add(out, "bpm", beat ? beat->bpm : 0.0);
  addInt(out, "beat", beat ? beat->beat : 0U);
  addInt(out, "bar", beat ? beat->bar : 0U);
  addInt(out, "beats_per_bar", beat ? beat->beatsPerBar : 4U);
}

Object getClock(RemoteHost& host) {
  Object out = accepted();
  addClock(out, host.leaderName(), host.leaderBeat());
  return out;
}

Object getMaster(RemoteHost& host) {
  const MasterState m = host.master();
  Object out = accepted();
  add(out, "reach", masterReachName(m.reach));
  add(out, "side", masterSideName(m.side));
  add(out, "crossfade", m.crossfade);
  addInt(out, "strips", m.strips);
  addInt(out, "on_program", m.onProgram);
  addInt(out, "on_side_a", m.onSideA);
  addInt(out, "on_side_b", m.onSideB);
  addInt(out, "reached", m.reached);
  addInt(out, "hold_on", m.holdOn);
  addInt(out, "blackout_on", m.blackoutOn);
  addInt(out, "shuffle_on", m.shuffleOn);
  addClock(out, host.leaderName(), host.masterLeaderBeat());
  return out;
}

std::string written(Object object) {
  return writeJson(JsonValue{std::move(object)});
}

} // namespace

std::optional<JsonValue> parseJsonValue(std::string_view text) noexcept {
  try {
    JsonValue out;
    if (!JsonReader(text).document(out)) {
      return std::nullopt;
    }
    return out;
  } catch (...) {
    return std::nullopt; // out of memory or similar: unreadable
  }
}

std::string writeJson(const JsonValue& value) {
  std::string out;
  append(out, value);
  return out;
}

std::optional<LeaderBeat> leaderBeatAt(const ClockView& clock, std::int64_t nowNs) noexcept {
  const std::int64_t period = clock.beatPeriodNs();
  if (!clock.valid || period <= 0 || clock.beatsPerBar == 0) {
    return std::nullopt;
  }
  // Beats from the clock's next beat to the one being played: -1 just before it.
  const std::int64_t since = nowNs - clock.nextBeatNs;
  const std::int64_t offset = since >= 0 ? since / period : -((-since + period - 1) / period);
  const auto perBar = static_cast<std::int64_t>(clock.beatsPerBar);
  const std::int64_t index =
      std::max<std::int64_t>(static_cast<std::int64_t>(clock.nextBarIndex) * perBar +
                                 static_cast<std::int64_t>(clock.nextBeatInBar) + offset,
                             0);
  LeaderBeat out;
  out.bpm = clock.bpm;
  out.beat = static_cast<std::uint32_t>(index % perBar) + 1U;
  out.bar = static_cast<std::uint64_t>(index / perBar);
  out.beatsPerBar = clock.beatsPerBar;
  return out;
}

std::string_view cueStateName(CueStateKind state) noexcept {
  switch (state) {
    case CueStateKind::Empty:
      return "empty";
    case CueStateKind::Preparing:
      return "preparing";
    case CueStateKind::Ready:
      return "ready";
    case CueStateKind::Armed:
      return "armed";
    case CueStateKind::Failed:
      return "failed";
  }
  return "empty";
}

std::string
handleRemoteRequest(std::string_view requestType, std::string_view requestJson, RemoteHost& host) {
  if (requestJson.size() > kMaxRemoteRequestBytes) {
    return written(
        rejected({"too_large",
                  "request data is over " + std::to_string(kMaxRemoteRequestBytes) + " bytes"}));
  }
  const auto request = parseJsonValue(requestJson.empty() ? std::string_view("{}") : requestJson);
  if (!request || request->object() == nullptr) {
    return written(rejected({"invalid_json", "request data must be one JSON object"}));
  }
  if (requestType == "Command") {
    return written(command(*request, host));
  }
  if (requestType == "GetStrips") {
    return written(getStrips(host));
  }
  if (requestType == "GetStrip") {
    return written(getStrip(*request, host));
  }
  if (requestType == "ListPresets") {
    return written(listPresets(*request, host));
  }
  if (requestType == "GetClock") {
    return written(getClock(host));
  }
  if (requestType == "GetMaster") {
    return written(getMaster(host));
  }
  return written(rejected({"unknown_request", {}}));
}

std::optional<RemoteEvent> remoteEvent(const Event& event, const std::vector<StripInfo>& strips) {
  Object data;
  std::string name;
  const auto strip = [&](const StripId& id) {
    add(data, "uuid", id);
    for (const auto& s : strips) {
      if (s.id == id) {
        addInt(data, "position", s.position);
      }
    }
  };
  if (const auto* changed = std::get_if<PresetChanged>(&event.payload)) {
    name = "PresetChanged";
    strip(changed->strip);
    add(data, "preset", changed->preset);
    add(data, "name", presetTitle(changed->preset));
  } else if (const auto* cue = std::get_if<CueState>(&event.payload)) {
    name = "CueState";
    strip(cue->strip);
    add(data, "state", cueStateName(cue->state));
    addInt(data, "elapsed_ms", cue->elapsedMs);
    add(data, "reason", cue->reason);
  } else if (const auto* fired = std::get_if<TakeFired>(&event.payload)) {
    name = "TakeFired";
    strip(fired->strip);
    add(data, "quantize", quantizeName(fired->boundary.quantize));
    addInt(data, "boundary_id", fired->boundary.id);
    add(data, "video_ns", fired->boundary.videoNs);
    addInt(data, "error_frames", fired->errorFrames);
  } else if (const auto* status = std::get_if<StatusEvent>(&event.payload)) {
    name = "Status";
    strip(status->strip);
    add(data, "status", status->status);
    add(data, "text", status->text);
  } else if (const auto* beat = std::get_if<BeatEvent>(&event.payload)) {
    name = "Beat";
    strip(beat->strip); // "" is the leader's own clock
    addInt(data, "beat", beat->beat);
    addInt(data, "bar", beat->bar);
    add(data, "bpm", static_cast<double>(beat->bpm));
  } else if (const auto* drop = std::get_if<DropEvent>(&event.payload)) {
    name = "Drop";
    strip(drop->strip);
  } else if (const auto* added = std::get_if<StripAdded>(&event.payload)) {
    name = "StripAdded";
    add(data, "uuid", added->strip);
    addInt(data, "position", added->position);
  } else if (const auto* removed = std::get_if<StripRemoved>(&event.payload)) {
    name = "StripRemoved";
    add(data, "uuid", removed->strip);
  } else if (const auto* master = std::get_if<MasterChanged>(&event.payload)) {
    name = "MasterChanged";
    add(data, "reach", masterReachName(master->reach));
    add(data, "side", masterSideName(master->side));
    add(data, "crossfade", master->crossfade);
  } else {
    return std::nullopt; // TakeArmed and LeaderChanged are not in docs/07's websocket list
  }
  add(data, "origin", originName(event.origin));
  addInt(data, "seq", event.seq);
  return RemoteEvent{std::move(name), written(std::move(data))};
}

} // namespace milkdobs::core
