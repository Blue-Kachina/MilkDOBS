// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// OSC out (docs/07 "OSC"). New in MilkDOBS.

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/OscFeedback.h"

using namespace milkdobs::core;

namespace {

std::vector<StripInfo> twoStrips() {
  StripInfo a;
  a.id = "a";
  a.position = 1;
  StripInfo b;
  b.id = "b";
  b.position = 2;
  return {a, b};
}

Event event(EventPayload payload) {
  Event e;
  e.payload = std::move(payload);
  return e;
}

} // namespace

TEST_CASE("feedback is the three documented addresses, by position", "[core][osc]") {
  const auto strips = twoStrips();
  const auto beat = oscFeedback(event(BeatEvent{"b", 41, 10, 128.0F}), strips);
  REQUIRE(beat.has_value());
  CHECK(beat->address == "/milkdobs/2/beat");
  CHECK(std::get<double>(beat->args.at(0)) == 41.0);

  const auto preset = oscFeedback(event(PresetChanged{"a", "Geiss/Fractal Sea.milkdawp"}), strips);
  REQUIRE(preset.has_value());
  CHECK(preset->address == "/milkdobs/1/preset");
  CHECK(std::get<std::string>(preset->args.at(0)) == "Fractal Sea");

  const auto cue = oscFeedback(event(CueState{"a", CueStateKind::Ready, 3, ""}), strips);
  REQUIRE(cue.has_value());
  CHECK(cue->address == "/milkdobs/1/cue_state");
  CHECK(std::get<std::string>(cue->args.at(0)) == "ready");

  CHECK_FALSE(oscFeedback(event(BeatEvent{"gone", 1, 0, 100.0F}), strips).has_value());
  CHECK_FALSE(oscFeedback(event(BeatEvent{"", 1, 0, 100.0F}), strips).has_value());
  CHECK_FALSE(oscFeedback(event(DropEvent{"a"}), strips).has_value());
}

TEST_CASE("an encoded message is padded and reads back", "[core][osc]") {
  for (const std::size_t length : {0U, 1U, 2U, 3U, 4U, 7U}) {
    const OscMessage sent{"/milkdobs/1/x", {std::string(length, 'n'), 7.0, 0.5}};
    const auto packet = encodeOscMessage(sent);
    CHECK(packet.size() % 4 == 0);
    const auto read = parseOscPacket(packet);
    REQUIRE(read.size() == 1);
    CHECK(read[0].address == sent.address);
    CHECK(read[0].args == sent.args);
  }
  // A beat count is an OSC int, as MilkDAWp2 sends it.
  const auto packet = encodeOscMessage({"/a", {3.0}});
  CHECK(static_cast<char>(packet[5]) == 'i');
}
