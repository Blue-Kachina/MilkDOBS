// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/OscInput.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <optional>

#include "milkdobs/core/SettingsSchema.h"

namespace milkdobs::core {

namespace {

constexpr std::size_t kMaxPacket = 8192;
constexpr std::size_t kMaxMessages = 64;
constexpr int kMaxDepth = 4;

/// Reads big-endian OSC fields; every read checks what is left.
class Reader {
public:
  explicit Reader(std::span<const std::byte> bytes) : bytes_(bytes) {}
  [[nodiscard]] std::size_t left() const { return bytes_.size() - at_; }
  bool skip(std::size_t n) {
    if (n > left()) {
      return false;
    }
    at_ += n;
    return true;
  }
  template <typename T> bool number(T& out) { // T: an unsigned integer
    if (left() < sizeof(T)) {
      return false;
    }
    out = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) {
      out = static_cast<T>(out << 8U) | static_cast<T>(std::to_integer<std::uint8_t>(bytes_[at_ + i]));
    }
    at_ += sizeof(T);
    return true;
  }
  bool text(std::string& out) { // zero-terminated, padded to 4
    const auto rest = bytes_.subspan(at_);
    const auto end = std::find(rest.begin(), rest.end(), std::byte{0});
    if (end == rest.end()) {
      return false;
    }
    const auto n = static_cast<std::size_t>(end - rest.begin());
    out.assign(reinterpret_cast<const char*>(rest.data()), n);
    return skip((n / 4 + 1) * 4);
  }
  bool part(std::size_t n, std::span<const std::byte>& out) {
    if (n > left()) {
      return false;
    }
    out = bytes_.subspan(at_, n);
    at_ += n;
    return true;
  }

private:
  std::span<const std::byte> bytes_;
  std::size_t at_ = 0;
};

bool readMessage(Reader& in, OscMessage& out) {
  if (!in.text(out.address) || out.address.empty() || out.address[0] != '/') {
    return false;
  }
  if (in.left() == 0) {
    return true; // some senders leave the type tags out when there are no arguments
  }
  std::string tags;
  if (!in.text(tags) || tags.empty() || tags[0] != ',') {
    return false;
  }
  for (const char tag : std::string_view(tags).substr(1)) {
    std::uint32_t u32 = 0;
    std::uint64_t u64 = 0;
    std::string text;
    switch (tag) {
    case 'i':
      if (!in.number(u32)) {
        return false;
      }
      out.args.emplace_back(static_cast<double>(std::bit_cast<std::int32_t>(u32)));
      break;
    case 'f':
      if (!in.number(u32)) {
        return false;
      }
      out.args.emplace_back(static_cast<double>(std::bit_cast<float>(u32)));
      break;
    case 'h':
      if (!in.number(u64)) {
        return false;
      }
      out.args.emplace_back(static_cast<double>(std::bit_cast<std::int64_t>(u64)));
      break;
    case 'd':
      if (!in.number(u64)) {
        return false;
      }
      out.args.emplace_back(std::bit_cast<double>(u64));
      break;
    case 's':
    case 'S':
      if (!in.text(text)) {
        return false;
      }
      out.args.emplace_back(std::move(text));
      break;
    case 'T':
      out.args.emplace_back(1.0);
      break;
    case 'F':
      out.args.emplace_back(0.0);
      break;
    default:
      return false; // a type whose size we don't know: nothing after it can be read
    }
  }
  return true;
}

bool readPacket(std::span<const std::byte> bytes, int depth, std::vector<OscMessage>& out) {
  constexpr std::string_view kBundle("#bundle\0", 8);
  const bool bundle = bytes.size() >= 16 && std::equal(kBundle.begin(), kBundle.end(), bytes.begin(), [](char c, std::byte b) {
                        return static_cast<std::byte>(c) == b;
                      });
  Reader in(bytes);
  if (!bundle) {
    OscMessage message;
    if (out.size() >= kMaxMessages || !readMessage(in, message)) {
      return false;
    }
    out.push_back(std::move(message));
    return true;
  }
  if (depth >= kMaxDepth || !in.skip(16)) {
    return false;
  }
  while (in.left() > 0) {
    std::uint32_t size = 0;
    std::span<const std::byte> part;
    if (!in.number(size) || !in.part(size, part) || !readPacket(part, depth + 1, out)) {
      return false;
    }
  }
  return true;
}

using Arg = std::variant<double, std::string>;

std::string textOf(const Arg& arg) {
  if (const auto* text = std::get_if<std::string>(&arg)) {
    return *text;
  }
  char buffer[32];
  // As float first: an OSC 0.1 is a 32-bit 0.1, and should read "0.1", not "0.10000000149011612".
  const double value = std::get<double>(arg);
  const auto narrow = static_cast<float>(value);
  const auto end = static_cast<double>(narrow) == value ? std::to_chars(buffer, buffer + sizeof(buffer), narrow)
                                                       : std::to_chars(buffer, buffer + sizeof(buffer), value);
  return {buffer, end.ptr};
}

std::optional<double> numberOf(const Arg& arg) {
  if (const auto* number = std::get_if<double>(&arg)) {
    return std::isfinite(*number) ? std::optional(*number) : std::nullopt;
  }
  const auto& text = std::get<std::string>(arg);
  double value = 0.0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
  return r.ec == std::errc{} && r.ptr == text.data() + text.size() && std::isfinite(value) ? std::optional(value)
                                                                                            : std::nullopt;
}

std::optional<Toggle> toggleOf(const Arg& arg) {
  if (const auto* number = std::get_if<double>(&arg)) {
    return *number != 0.0 ? Toggle::On : Toggle::Off;
  }
  const auto& text = std::get<std::string>(arg);
  return text == "on"       ? std::optional(Toggle::On)
         : text == "off"    ? std::optional(Toggle::Off)
         : text == "toggle" ? std::optional(Toggle::Toggle)
                            : std::nullopt;
}

std::optional<Target> targetOf(std::string_view name, const std::vector<StripInfo>& strips) {
  if (name == "all" || name == "*") {
    return TargetAll{};
  }
  if (name == "master") {
    return TargetMaster{};
  }
  if (name == "leader") {
    return TargetLeader{};
  }
  std::uint32_t position = 0;
  const auto r = std::from_chars(name.data(), name.data() + name.size(), position);
  if (r.ec != std::errc{} || r.ptr != name.data() + name.size() || position == 0) {
    return std::nullopt;
  }
  for (const auto& strip : strips) {
    if (strip.position == position) {
      return TargetStrip{strip.id};
    }
  }
  return std::nullopt;
}

/// The preset that may follow a verb's own arguments. Only text: controllers send numbers of their own.
std::string presetAt(const std::vector<Arg>& args, std::size_t index) {
  const auto* text = index < args.size() ? std::get_if<std::string>(&args[index]) : nullptr;
  return text != nullptr ? *text : std::string{};
}

/// Fills `out` for `verb` from the arguments, in the order of docs/07's verb table. False: they make no sense.
bool readArgs(Verb verb, const std::vector<Arg>& args, Args& out) {
  switch (verb) {
  case Verb::Hold:
  case Verb::Blackout:
  case Verb::Shuffle:
  case Verb::IgnoreMaster:
    out.toggle = args.empty() ? std::optional(Toggle::Toggle) : toggleOf(args[0]);
    out.value = args.size() > 1 ? textOf(args[1]) : std::string{};
    return out.toggle.has_value();
  case Verb::Favourite: // the state, then a preset; without one, the LIVE preset
    out.toggle = args.empty() ? std::optional(Toggle::Toggle) : toggleOf(args[0]);
    out.text = presetAt(args, 1);
    return out.toggle.has_value();
  case Verb::Cue:
  case Verb::SetLeader:
  case Verb::MasterReach:
  case Verb::Group:
    out.text = args.empty() ? std::string{} : textOf(args[0]);
    return !out.text.empty();
  case Verb::CueNext:
  case Verb::CuePrev:
  case Verb::CueRandom:
    out.text = args.empty() || std::holds_alternative<double>(args[0]) ? std::string{} : textOf(args[0]);
    return true;
  case Verb::Take:
  case Verb::TakeAll:
    for (const auto& arg : args) {
      const auto* word = std::get_if<std::string>(&arg);
      if (word == nullptr) {
        continue; // a button's 1
      }
      if (*word == "blend" || *word == "cut") {
        out.blend = *word == "blend";
      } else if (const auto q = parseQuantize(*word)) {
        out.quantize = q;
      } else {
        return false;
      }
    }
    return true;
  case Verb::Set: {
    if (args.size() < 2) {
      return false;
    }
    out.text = textOf(args[0]);
    out.value = textOf(args[1]);
    out.number = numberOf(args[1]).value_or(0.0);
    return !out.text.empty();
  }
  case Verb::Tag:
    if (args.size() < 2 || (textOf(args[0]) != "add" && textOf(args[0]) != "remove")) {
      return false;
    }
    out.toggle = textOf(args[0]) == "add" ? Toggle::On : Toggle::Off;
    out.text = textOf(args[1]);
    out.value = presetAt(args, 2);
    return !out.text.empty();
  case Verb::Follow: {
    out.text = args.empty() ? std::string{} : textOf(args[0]);
    out.number = args.size() > 1 ? numberOf(args[1]).value_or(-1.0) : 0.0; // -1: the bus refuses it
    return !out.text.empty();
  }
  case Verb::Link:
  case Verb::Rate:
  case Verb::Crossfade:
  case Verb::TempoScale: {
    const auto number = args.empty() ? std::nullopt : numberOf(args[0]);
    out.number = number.value_or(0.0);
    if (verb == Verb::Rate) {
      out.text = presetAt(args, 1);
    }
    return number.has_value();
  }
  case Verb::Cut:
  case Verb::Back:
  case Verb::Cancel:
  case Verb::Tap:
  case Verb::Panic:
    return true;
  }
  return false;
}

/// Verbs a momentary button fires: its release (a lone 0) must do nothing.
bool isTrigger(Verb verb) {
  switch (verb) {
  case Verb::CueNext:
  case Verb::CuePrev:
  case Verb::CueRandom:
  case Verb::Take:
  case Verb::TakeAll:
  case Verb::Cut:
  case Verb::Back:
  case Verb::Cancel:
  case Verb::Tap:
  case Verb::Panic:
    return true;
  default:
    return false;
  }
}

} // namespace

std::vector<OscMessage> parseOscPacket(std::span<const std::byte> packet) {
  std::vector<OscMessage> out;
  if (packet.empty() || packet.size() > kMaxPacket || !readPacket(packet, 0, out)) {
    return {};
  }
  return out;
}

std::vector<Command> commandsFromOsc(const OscMessage& message, const std::vector<StripInfo>& strips) {
  constexpr std::string_view prefix = "/milkdobs/";
  std::string_view rest = message.address;
  if (rest.substr(0, prefix.size()) != prefix) {
    return {};
  }
  rest.remove_prefix(prefix.size());
  const auto slash = rest.find('/');
  if (slash == std::string_view::npos) {
    return {};
  }
  const auto target = targetOf(rest.substr(0, slash), strips);
  const std::string_view word = rest.substr(slash + 1);
  if (!target) {
    return {};
  }

  std::vector<Verb> verbs;
  std::vector<Arg> args = message.args;
  if (word == "next" || word == "prev" || word == "random") {
    verbs = {word == "next" ? Verb::CueNext : word == "prev" ? Verb::CuePrev : Verb::CueRandom, Verb::Take};
  } else if (const auto verb = parseVerb(word)) {
    verbs = {*verb};
  } else {
    const auto& keys = knownKeys();
    if (std::none_of(keys.begin(), keys.end(), [&](const auto& key) { return key.name == word; })) {
      return {};
    }
    verbs = {Verb::Set};
    args.insert(args.begin(), std::string(word));
  }
  if (isTrigger(verbs[0]) && args.size() == 1 && std::holds_alternative<double>(args[0]) && std::get<double>(args[0]) == 0.0) {
    return {};
  }

  std::vector<Command> out;
  for (const Verb verb : verbs) {
    Command command;
    command.target = *target;
    command.verb = verb;
    command.origin = Origin::Osc;
    if (verbs.size() == 1 && !readArgs(verb, args, command.args)) {
      return {};
    }
    out.push_back(std::move(command));
  }
  return out;
}

bool RateLimiter::allow(std::int64_t nowNs) noexcept {
  if (lastNs_ != 0 && nowNs > lastNs_) {
    tokens_ = std::min(rate_, tokens_ + static_cast<double>(nowNs - lastNs_) * 1.0e-9 * rate_);
  }
  lastNs_ = nowNs;
  if (tokens_ < 1.0) {
    return false;
  }
  tokens_ -= 1.0;
  return true;
}

} // namespace milkdobs::core
