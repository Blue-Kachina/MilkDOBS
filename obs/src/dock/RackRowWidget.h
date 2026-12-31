// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One row of the rack (docs/06 "What a strip contains"). It shows a core::RackRow and nothing of its own, except the
// picture widgets, which exist only while the row can be seen.

#pragma once

#include <QElapsedTimer>
#include <array>
#include <cstdint>
#include <string>

#include "dock/DockHost.h"
#include "dock/DockWidgets.h"
#include "milkdobs/core/RackModel.h"

class QComboBox;
class QLabel;
class QProgressBar;
class QLineEdit;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace milkdobs::obs {

class IntervalBox;
class RackWidget;

class RackRowWidget final : public Card {
public:
  RackRowWidget(RackWidget& rack, const core::StripId& id, std::uint32_t position);

  [[nodiscard]] std::uint32_t position() const noexcept { return position_; }
  [[nodiscard]] const core::StripId& stripId() const noexcept { return id_; }
  [[nodiscard]] QString titleText() const; ///< "<position>  <name>", as the header says it.
  [[nodiscard]] QString tallyText() const; ///< PGM, PVW or Off: what the dot shows.

  void present(const core::RackRow& row, const core::StripSnapshot& snapshot, std::int64_t nowNs);
  /// Makes, keeps or drops the LIVE picture and the one of the cue: only while this row draws them and they can be seen
  /// in `viewport`, the rows' scroll area.
  void updatePictures(bool live, bool cue, int fps, const QWidget* viewport);
  void dropPictures();

protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  /// A box that holds a live picture, or a word while there is none.
  struct PictureSlot {
    QWidget* box = nullptr;
    QLabel* text = nullptr;
    QWidget* picture = nullptr;
    int fps = 0;
    bool seen = false; // in view on the last tick: a row that was just added has no real geometry yet
    QElapsedTimer unseen;
    QElapsedTimer retry;
  };
  static void buildSlot(PictureSlot& slot, QWidget* parent, int width, int height, const QString& word);
  void updateSlot(PictureSlot& slot, bool cue, bool wanted, int fps, const QWidget* viewport);
  static void dropSlot(PictureSlot& slot);
  void buildDrawer();
  void buildCuePanel(QVBoxLayout* into);
  void buildFilters(QVBoxLayout* into);
  void showFilters(const core::RackRow& row);
  void sendFilterText();
  void setDropping(bool on);
  void selectWhenUsed();
  void showCue(const core::RackRow& row, std::int64_t nowNs);
  void showDrawer(const core::RackRow& row, const core::StripSnapshot& snapshot);
  QPushButton*
  actionButton(QWidget* parent, const char* key, const QString& text, core::RackAction action, bool lights);

  RackWidget& rack_;
  core::StripId id_;
  std::uint32_t position_;
  QString prefix_;

  ElidedButton* header_ = nullptr;
  QLabel* side_ = nullptr;    ///< In the title's line: only while there is no thumbnail.
  QLabel* sideTag_ = nullptr; ///< On the thumbnail, while there is no live picture; that one draws its own.
  QImage sideImage_;
  core::CrossfadeGroup sideShown_ = core::CrossfadeGroup::None;
  void showSide(const core::RackRow& row);
  void placeInfo();
  QLabel* blacked_ = nullptr;
  QLabel* ignores_ = nullptr;
  QLabel* link_ = nullptr;
  QLabel* follows_ = nullptr;
  GlyphLabel* funnel_ = nullptr; ///< Next, Random and auto do not pick from the whole folder.
  TallyDot* tally_ = nullptr;
  QWidget* body_ = nullptr; // thumbnail, meter and the two lines
  PictureSlot live_;
  QProgressBar* level_ = nullptr;
  ElidedLabel* preset_ = nullptr;
  ElidedLabel* cue_ = nullptr;
  ElidedLabel* status_ = nullptr;
  QPushButton* info_ = nullptr;
  QPushButton* shuffle_ = nullptr;
  QPushButton* ignoreMaster_ = nullptr;
  QPushButton* hold_ = nullptr;
  QPushButton* blackout_ = nullptr;
  QPushButton* more_ = nullptr;

  std::string preparing_; // the preset being prepared, and since when
  std::int64_t preparingSince_ = 0;

  // ---- Under More ----
  QWidget* drawer_ = nullptr;
  DropZone* dropZone_ = nullptr; // while nothing waits to be taken; then the panel takes its place
  QWidget* cuePanel_ = nullptr;
  bool dropping_ = false; // a preset is being dragged over the row
  PictureSlot upNext_;
  QPushButton* cuePreview_ = nullptr;
  Knob fade_;
  QLabel* fadeValue_ = nullptr;
  QPushButton* take_ = nullptr;
  QPushButton* cut_ = nullptr;
  QComboBox* sideCombo_ = nullptr;
  std::array<Knob, 8> macros_;
  std::array<ElidedLabel*, 8> macroNames_{};
  void nameMacro(std::size_t index, const core::RackRow& row);
  Knob drift_;
  double driftShown_ = 0.0; ///< What the settings last said, or what was sent since.
  QLabel* driftValue_ = nullptr;
  QComboBox* driftEvery_ = nullptr;
  QComboBox* audio_ = nullptr;
  QComboBox* texture_ = nullptr;
  QLineEdit* filterText_ = nullptr;
  QTimer* filterTyped_ = nullptr; // runs from the last letter until the text is sent
  QComboBox* filterShow_ = nullptr;
  PickBox* filterTag_ = nullptr;
  ElidedLabel* filterCount_ = nullptr;
  QPushButton* filterClear_ = nullptr;
  void openFilterInLibrary();
  std::string filterTextShown_;
  QLabel* beat_ = nullptr;
  QComboBox* auto_ = nullptr;
  IntervalBox* interval_ = nullptr;
  QLabel* held_ = nullptr; ///< "on hold", beside the interval.
  core::StripSnapshot::Mode modeShown_ = core::StripSnapshot::Mode::Manual;
  void showInterval(core::StripSnapshot::Mode mode, const RowSettings& settings);
  ElidedLabel* summary_ = nullptr;
  QPushButton* setup_ = nullptr;
  QWidget* setupBox_ = nullptr; // audio, auto, link and follow: a second step
  QComboBox* linkCombo_ = nullptr;
  QComboBox* followCombo_ = nullptr;
  QSpinBox* followOffset_ = nullptr;
  std::int64_t audioReadNs_ = 0;
  std::int64_t followOffsetShown_ = -1;
  std::string follow_; // what the bus says, for the offset box
};

} // namespace milkdobs::obs
