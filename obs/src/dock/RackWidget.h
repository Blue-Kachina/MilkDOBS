// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The side rack of docs/06: what is going on above the rows, the master's transport and PANIC below them. A thin view over core::RackList: it
// reads the host 30 times a second and sends ControlBus commands. It owns no state of a source, and needs no OBS.

#pragma once

#include <QTimer>
#include <QWidget>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "dock/DockHost.h"
#include "dock/DockWidgets.h"
#include "milkdobs/core/KeyboardMap.h"
#include "milkdobs/core/RackModel.h"

class QAction;
class QComboBox;
class QBoxLayout;
class QGridLayout;
class QLabel;
class QMenu;
class QVBoxLayout;

namespace milkdobs::obs {

class PresetInfoPopover;
class RackRowWidget;

/// How the user looks at the rack, kept per scene collection. Nothing about the sources.
struct ViewPrefs {
  core::ViewFilter filter = core::ViewFilter::All;
  bool programFirst = false;
  int thumbnailFps = core::kDefaultThumbnailFps;
  std::set<core::StripId> noCuePreview{}; ///< Strips whose cue preview is turned off.
  bool operator==(const ViewPrefs&) const = default;
};
/// The persisted names of the view filter: "all", "program", "program_preview", "showing".
[[nodiscard]] std::string_view viewFilterName(core::ViewFilter filter) noexcept;
[[nodiscard]] core::ViewFilter parseViewFilter(std::string_view name) noexcept; ///< All when unknown.

/// The dock's reading of a key event (docs/06 "Keyboard"); what it means is core::mapKey's business.
[[nodiscard]] core::KeyPress keyPressOf(int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat) noexcept;
/// "space", "shift+space", "ctrl+2": the test hook's spelling of a key.
[[nodiscard]] std::optional<core::KeyPress> parseKeyName(std::string_view name);

/// The drag that the library dock starts to cue a preset onto a row: the preset id, UTF-8 (proposed).
inline constexpr const char* kPresetMimeType = "application/x-milkdobs-preset";

class RackWidget final : public QWidget {
public:
  explicit RackWidget(DockHost& host, QWidget* parent = nullptr);
  ~RackWidget() override;

  [[nodiscard]] QSize sizeHint() const override { return {400, 640}; } // docs/06: opens narrow, at the side

  /// One tick: read the host, show it, send what a moved fader has to say. The timer does it while visible.
  void refresh();
  /// Before the host goes: no more ticks, and every row and picture (which hold source references) is dropped.
  void stop();
  /// Another scene collection: no ghosts, no selection, nothing open; rows and pictures are dropped now.
  void reset();
  /// The collection that was open is being dropped: its view preferences go with it, then reset(). A collection with
  /// preferences of its own sets them after this; a new one is never told anything, and so starts with the defaults.
  void forgetCollection();

  /// One row as it is on screen, for the test hook (T30, T31).
  struct ShownRow {
    core::StripId id;
    std::uint32_t position = 0;
    QString title;
    QString tally;
  };
  [[nodiscard]] std::vector<ShownRow> shownRows() const; ///< In the order they are laid out, ghosts included.
  [[nodiscard]] std::uint64_t ticks() const noexcept { return ticks_; } ///< refresh() calls so far: the "UI tick".

  /// What a key does while the dock has the focus. False when it is not one of the dock's keys.
  bool handleKey(const core::KeyPress& press);
  /// A preset dropped on a row: cue it there.
  bool cueOnStrip(const core::StripId& id, const std::string& presetId);

  /// Test hook: a control of this dock by object name ("strip1.next", "master.panic"), a menu entry
  /// ("menu.quantize.2bars"), "key.<name>" or "select.<n>[.toggle|.range]". No event is made: the control's own
  /// click, or the function a key would call. False when there is no such control or it is disabled.
  bool press(const std::string& control);
  /// Test hook: a slider or dial (0-1), a combo box (its index) or a spin box (its value).
  bool set(const std::string& control, double value);

  /// In position order: what the library cues into.
  [[nodiscard]] std::vector<core::StripId> selection() const { return list_.selection(); }
  [[nodiscard]] ViewPrefs viewPrefs() const { return prefs_; }
  void setViewPrefs(const ViewPrefs& prefs);
  /// Called each time the dock is shown.
  std::function<void()> onShow;

  /// Installed on the dock's buttons: Qt would use Left and Right to move the focus, docs/06 has them as Prev and Next.
  bool eventFilter(QObject* watched, QEvent* event) override;

  // ---- For the rows ----
  [[nodiscard]] DockHost& host() noexcept { return host_; }
  [[nodiscard]] QString t(const char* key) const; ///< "MilkDOBS.Dock.<key>".
  void rowAct(const core::StripId& id, core::RackAction action, const core::RackValue& value, const QString& label);
  void clickHeader(const core::StripId& id, core::SelectMode mode);
  /// Something in the row was used: select it, unless it is part of the selection already.
  void useRow(const core::StripId& id);
  void toggleOpen(const core::StripId& id);
  void toggleCuePreview(const core::StripId& id);
  /// The open row's second step. It stays as it is when another row is opened.
  void toggleSetup();
  [[nodiscard]] bool setupOpen() const noexcept { return setupOpen_; }
  /// Sends what the action means for `target`, and says what came of it unless `label` is empty.
  core::Result
  send(core::RackAction action, const core::Target& target, const core::RackValue& value, const QString& label);
  void say(const QString& message);
  /// About the preset that the strip shows now.
  void openInfo(const core::StripId& id, const QWidget& beside);
  /// A change to a preset that `command` names.
  void edit(const core::Command& command, const QString& label);
  /// The strips of the last tick, for the follow menu.
  [[nodiscard]] const std::vector<core::RackStrip>& strips() const noexcept { return strips_; }

protected:
  bool event(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

private:
  void buildHeader(QVBoxLayout* into);
  void clearFilters();
  void buildBar(QVBoxLayout* into);
  void buildTempo();
  void openTempo();
  /// What a user could press now. The tempo popover counts as open: the test hook must not put it on the desktop.
  [[nodiscard]] bool usable(const QWidget& control) const;
  QPushButton* masterButton(QBoxLayout* to,
                            const char* name,
                            const QString& text,
                            const QString& label,
                            core::RackAction action,
                            bool lights);
  void arrange();
  void buildMenu(QWidget* owner);
  void applyViewPrefs();
  void refreshRows(std::int64_t nowNs);
  void layoutRows(const std::vector<core::StripId>& order);
  /// Tab goes through the header, the rows as laid out, then the transport; Qt's own order is that of creation.
  void orderTabs();
  void refreshMaster(const core::MasterState& m, std::int64_t nowNs);
  void report(const core::Result& result, const QString& label);
  void dropRows();

  DockHost& host_;
  core::RackList list_;
  ViewPrefs prefs_;
  QTimer timer_;
  std::vector<core::RackStrip> strips_;
  std::map<core::StripId, RackRowWidget*> rows_;
  std::vector<core::StripId> order_; // as laid out
  std::uint32_t columns_ = 0;

  // A wide dock puts the bar's groups side by side; it does not stretch them.
  QWidget* bar_ = nullptr;
  QGridLayout* barGrid_ = nullptr;
  std::array<QWidget*, 2> barGroups_{}; // the display (tempo, when, crossfader) and the buttons
  int barColumns_ = 0;

  PassingScrollArea* scroll_ = nullptr;
  QGridLayout* grid_ = nullptr;
  QWidget* rowsBox_ = nullptr;
  QLabel* empty_ = nullptr;
  ElidedLabel* message_ = nullptr;
  std::int64_t messageNs_ = 0; // when it was said; 0: the resting line
  std::uint64_t ticks_ = 0;
  bool setupOpen_ = false;
  QPushButton* tempo_ = nullptr; // the readout; it opens the popover
  Card* tempoBox_ = nullptr;
  PresetInfoPopover* info_ = nullptr;
  bool pressedByHook_ = false; ///< Popovers stay off the desktop.
  QLabel* position_ = nullptr;
  std::array<BeatLamp*, 4> beats_{};
  QComboBox* leader_ = nullptr;
  QPushButton* shuffle_ = nullptr;
  QPushButton* hold_ = nullptr;
  QPushButton* blackout_ = nullptr;
  QPushButton* reachProgram_ = nullptr;
  std::uint32_t shown_ = 0; // rows, without those of removed sources
  std::uint32_t inRack_ = 0; // filtered out or not
  std::array<QPushButton*, 3> sides_{}; // A, both, B
  QPushButton* showAll_ = nullptr;
  QComboBox* quantize_ = nullptr;
  QMenu* menu_ = nullptr;
  std::vector<std::pair<core::ViewFilter, QAction*>> menuFilter_;
  std::vector<std::pair<int, QAction*>> menuFps_;
  QAction* menuProgramFirst_ = nullptr;
  QAction* menuFloating_ = nullptr;
  QPushButton* close_ = nullptr; ///< Only while the dock floats: docked, it is a part of OBS's window.
  Knob crossfade_;
};

} // namespace milkdobs::obs
