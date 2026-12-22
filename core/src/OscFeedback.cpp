// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/OscFeedback.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <string>

#include "milkdobs/core/RackModel.h"
#include "milkdobs/core/RemoteJson.h"

namespace milkdobs::core {

namespace {

void appendText(std::vector<std::byte>& out,
                const std::string& text) { // zero-terminated, padded to 4
  for (const char c : text) {
    if (c == '\0') {
      break;
    }
    out.push_back(static_cast<std::byte>(c));
  }
  do {
    out.push_back(std::byte{0});
  } while (out.size() % 4 != 0);
}

void appendWord(std::vector<std::byte>& out, std::uint32_t value) { // big-endian
  for (int shift = 24; shift >= 0; shift -= 8) {
    out.push_back(static_cast<std::byte>((value >> static_cast<unsigned>(shift)) & 0xFFU));
  }
}

bool isInt(double value) {
  return std::floor(value) == value && std::fabs(value) <= 2147483647.0;
}

} // namespace

std::vector<std::byte> encodeOscMessage(const OscMessage& message) {
  std::vector<std::byte> out;
  appendText(out, message.address);
  std::string tags = ",";
  for (const auto& arg : message.args) {
    const auto* number = std::get_if<double>(&arg);
    tags += number == nullptr ? 's' : isInt(*number) ? 'i' : 'f';
  }
  appendText(out, tags);
  for (const auto& arg : message.args) {
    if (const auto* text = std::get_if<std::string>(&arg)) {
      appendText(out, *text);
    } else if (const double number = std::get<double>(arg); isInt(number)) {
      appendWord(out, std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(number)));
    } else {
      appendWord(out, std::bit_cast<std::uint32_t>(static_cast<float>(number)));
    }
  }
  return out;
}

std::optional<OscMessage> oscFeedback(const Event& event, const std::vector<StripInfo>& strips) {
  const auto message = [&](const StripId& id,
                           const char* what,
                           std::variant<double, std::string> value) -> std::optional<OscMessage> {
    for (const auto& strip : strips) {
      if (strip.id == id) {
        return OscMessage{"/milkdobs/" + std::to_string(strip.position) + "/" + what,
                          {std::move(value)}};
      }
    }
    return std::nullopt;
  };
  if (const auto* beat = std::get_if<BeatEvent>(&event.payload)) {
    // An OSC int is 32 bits; a beat count does not get near that in one sitting.
    return message(beat->strip, "beat", static_cast<double>(beat->beat & 0x7FFFFFFFULL));
  }
  if (const auto* preset = std::get_if<PresetChanged>(&event.payload)) {
    return message(preset->strip, "preset", presetTitle(preset->preset));
  }
  if (const auto* cue = std::get_if<CueState>(&event.payload)) {
    return message(cue->strip, "cue_state", std::string(cueStateName(cue->state)));
  }
  return std::nullopt;
}

} // namespace milkdobs::core
