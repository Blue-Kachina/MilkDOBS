// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The obs-websocket vendor API (docs/07 "obs-websocket vendor API") without OBS: request JSON in,
// ControlBus commands out, replies and events as JSON. The OBS adapter only moves the text between
// obs-websocket and here.
//
// obs-websocket hands vendor data over as obs_data, and obs_data can only hold arrays of OBJECTS:
// an array of strings or numbers arrives (and leaves) empty. So every array in a reply holds
// objects, and requests take lists either as [{"uuid":"…"}] / [{"tag":"…"}] or as one
// comma-separated string.
//
// Every reply has "result": "accepted", "queued" or "rejected"; a rejected one has "reason" (a
// stable code) and usually "detail" (words for a human).

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "milkdobs/core/ControlBus.h"

namespace milkdobs::core {

// --- A small JSON value, for nested requests and replies
// ------------------------------------------------------
struct JsonMember;
struct JsonValue {
  using Array = std::vector<JsonValue>;
  using Object = std::vector<JsonMember>; ///< Keeps the order it was written in.
  /// Null at first. `= nullptr` here does not compile with Clang: it needs JsonMember, which is not complete yet.
  std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, Array, Object> data;

  [[nodiscard]] const bool* boolean() const noexcept { return std::get_if<bool>(&data); }
  [[nodiscard]] const std::string* text() const noexcept { return std::get_if<std::string>(&data); }
  [[nodiscard]] const Array* array() const noexcept { return std::get_if<Array>(&data); }
  [[nodiscard]] const Object* object() const noexcept { return std::get_if<Object>(&data); }
  /// An integer or a real, or nothing.
  [[nodiscard]] std::optional<double> number() const noexcept;
  /// A whole number (2 or 2.0), or nothing.
  [[nodiscard]] std::optional<std::int64_t> integer() const noexcept;
  /// The member of an object, or nullptr.
  [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;
};
struct JsonMember {
  std::string key;
  JsonValue value;
};

/// One well-formed JSON value and nothing after it, nested at most 8 deep. Never throws.
[[nodiscard]] std::optional<JsonValue> parseJsonValue(std::string_view text) noexcept;
[[nodiscard]] std::string writeJson(const JsonValue& value);

// --- The vendor API
// --------------------------------------------------------------------------------------------
inline constexpr std::string_view kRemoteVendorName = "milkdobs"; ///< Persisted: never rename.
inline constexpr std::size_t kMaxRemoteRequestBytes = 8192;
inline constexpr std::size_t kMaxListPresets = 500;
/// The request types, in the order of docs/07. Persisted: never rename.
inline constexpr const char* kRemoteRequestTypes[] = {
    "GetStrips", "GetStrip", "Command", "ListPresets", "GetClock", "GetMaster"};

/// The leader's clock as GetClock and GetMaster show it.
struct LeaderBeat {
  double bpm = 0.0;
  std::uint32_t beat = 1; ///< 1-based position in the bar.
  std::uint64_t bar = 0;
  std::uint32_t beatsPerBar = 4;
};
/// The beat being played at `nowNs`; nothing without a clock. `clock` may be a few beats old.
[[nodiscard]] std::optional<LeaderBeat> leaderBeatAt(const ClockView& clock,
                                                     std::int64_t nowNs) noexcept;

/// One strip for GetStrips and GetStrip: the worker's snapshot, what the bus knows, and what only
/// the host knows.
struct StripView {
  StripSnapshot snapshot;
  StripInfo info;
  std::string name;   ///< The source's name in OBS.
  std::string status; ///< The status's name.
  std::string statusText;
  StripSnapshot::Tally tally = StripSnapshot::Tally::None;
};

struct PresetEntry {
  std::string id;   ///< Folder-relative: what `cue` takes.
  std::string name; ///< As shown.
  int rating = 0;
  std::vector<std::string> tags;
  double lastPrepareMs = 0.0; ///< 0: never measured.
};

/// What the request handler needs from whoever hosts it. Called on the requester's thread, never
/// the render path.
class RemoteHost {
public:
  virtual ~RemoteHost() = default;
  [[nodiscard]] virtual std::vector<StripInfo> stripInfos() = 0; ///< In position order.
  [[nodiscard]] virtual std::optional<StripView> stripView(const StripInfo& info) = 0;
  [[nodiscard]] virtual Result submit(const Command& command) = 0;
  /// The library of `strip`'s preset folder.
  [[nodiscard]] virtual std::vector<PresetEntry> presets(const StripId& strip) = 0;
  [[nodiscard]] virtual std::string leaderName() = 0; ///< "none", "tap" or a strip UUID.
  [[nodiscard]] virtual std::optional<LeaderBeat> leaderBeat() = 0;       ///< GetClock.
  [[nodiscard]] virtual std::optional<LeaderBeat> masterLeaderBeat() = 0; ///< GetMaster.
  [[nodiscard]] virtual MasterState master() = 0;
  virtual void setBeatEvents(bool on) = 0;
  [[nodiscard]] virtual std::int64_t
  nowNs() = 0; ///< On the time base of the boundaries (OBS video time).
};

/// One vendor request: the reply as a JSON object. `requestJson` empty means {}. Never throws for
/// bad input.
[[nodiscard]] std::string
handleRemoteRequest(std::string_view requestType, std::string_view requestJson, RemoteHost& host);

[[nodiscard]] std::string_view cueStateName(CueStateKind state) noexcept;

struct RemoteEvent {
  std::string name; ///< PresetChanged, CueState, TakeFired, Status, Beat, Drop, StripAdded,
                    ///< StripRemoved, MasterChanged.
  std::string json;
};
/// The vendor event for a bus event, or nothing for one that docs/07 does not send. `strips`
/// supplies positions.
[[nodiscard]] std::optional<RemoteEvent> remoteEvent(const Event& event,
                                                     const std::vector<StripInfo>& strips);

} // namespace milkdobs::core
