// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// What the controller dock needs from whoever hosts it. ControllerDock.cpp answers from OBS and the Runtime; the
// widget tests answer from a ControlBus of their own. The widgets see nothing else, so they build and run without OBS.
// UI thread only.

#pragma once

#include <QString>
#include <cstdint>
#include <string>
#include <vector>

#include "dock/PresetFacts.h"
#include "milkdobs/core/LibraryModel.h"
#include "milkdobs/core/RackModel.h"

class QWidget;

namespace milkdobs::obs {

/// One entry of a menu of inputs. Audio: "none", "mix:1".."mix:6" or an audio source's uuid.
struct InputChoice {
  std::string id;
  std::string name;
};

/// The settings of one source that the open row shows and the snapshot does not carry.
struct RowSettings {
  std::string audioId;
  std::string textureId;         ///< The preset texture source's uuid; "" for none.
  int intervalBars = 8;          ///< Beat and Energy.
  double intervalSeconds = 30.0; ///< Timed and Hybrid.
  std::vector<std::string> tags; ///< Every tag in use among the source's presets.
  double drift = 0.0;            ///< `macro_drift`, 0-1.
  std::string driftEvery = "bar";
};

class DockHost {
public:
  virtual ~DockHost() = default;

  /// A string from data/locale, by its full key.
  [[nodiscard]] virtual QString text(const char* key) const = 0;
  /// OBS video time.
  [[nodiscard]] virtual std::int64_t nowNs() const = 0;
  /// Every strip that still has a source: the bus's record, the snapshot with its name and tally, and whether the
  /// source can show its picture. `previewMatters`: the view filter asks for `inPreviewScene`, which costs more.
  [[nodiscard]] virtual std::vector<core::RackStrip> strips(bool previewMatters) = 0;
  [[nodiscard]] virtual core::MasterState master() = 0;
  [[nodiscard]] virtual core::ClockView leaderClock(std::int64_t nowNs) = 0;
  virtual core::Result submit(const core::Command& command) = 0;

  [[nodiscard]] virtual std::vector<InputChoice> audioInputs() = 0;
  /// What the presets of strip `id` can show as a texture: "" is none, the others are video sources and scenes.
  [[nodiscard]] virtual std::vector<InputChoice> textureInputs(const core::StripId& id) = 0;
  [[nodiscard]] virtual RowSettings settingsOf(const core::StripId& id) = 0;
  /// Keeps `audio_source_name` with `audio_source_uuid`, which `set` alone would leave naming the old input.
  virtual void nameAudioInput(const core::StripId& id, const std::string& name) = 0;

  /// The absolute path of what the strip shows, "" when it shows nothing.
  [[nodiscard]] virtual std::string livePresetOf(const core::StripId& id) = 0;
  [[nodiscard]] virtual PresetFacts presetFacts(const std::string& preset) = 0;
  /// To the clipboard.
  virtual void copyText(const QString& text) = 0;

  /// A live picture of the source (SourceDisplay.h), or nullptr when there is none to be had.
  [[nodiscard]] virtual QWidget* createDisplay(QWidget* parent, const std::string& uuid, int maxFps) = 0;
  /// What is up next on this strip, black while its cue is not ready; nullptr when there is none to be had. The newest
  /// one is the only one that draws.
  [[nodiscard]] virtual QWidget* createCueDisplay(QWidget* parent, const std::string& uuid, int maxFps) = 0;
  /// The "/" key: show the library dock and put the cursor in its search box.
  virtual void focusLibrary() = 0;
  /// Shows the library dock with the presets that `filter` lets through.
  virtual void showInLibrary(const core::PresetFilter& filter) = 0;

  /// Whether the dock is a window of its own. OBS takes a dock's float button away while its docks are locked, so the
  /// dock has a switch of its own.
  [[nodiscard]] virtual bool floating() = 0;
  virtual void setFloating(bool on) = 0;
  /// Closes the dock, as OBS's own button does: its Docks menu brings it back.
  virtual void closeDock() = 0;
};

} // namespace milkdobs::obs
