// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One row of the rack (docs/06 "What a strip contains"). It shows a core::RackRow and nothing of its own, except the
// picture widgets, which exist only while the row can be seen.

#pragma once

#include <QElapsedTimer>
#include <QFrame>

#include <array>
#include <cstdint>
#include <string>

#include "dock/DockWidgets.h"
#include "milkdobs/core/RackModel.h"

class QComboBox;
class QLabel;
class QProgressBar;
class QSpinBox;

namespace milkdobs::obs {

class RackWidget;

class RackRowWidget final : public QFrame {
public:
  RackRowWidget(RackWidget& rack, const core::StripId& id, std::uint32_t position);

  [[nodiscard]] std::uint32_t position() const noexcept { return position_; }
  [[nodiscard]] const core::StripId& stripId() const noexcept { return id_; }

  /// `compact`: nine rows or more are visible (docs/06 "Scale behaviour").
  void present(const core::RackRow& row, const core::StripSnapshot& snapshot, bool compact, std::int64_t nowNs);
  /// Makes, keeps or drops the LIVE picture: only while this row draws one and can be seen in `viewport`, the
  /// rows' scroll area.
  void updatePicture(bool wanted, int fps, const QWidget* viewport);
  void dropPicture();
  [[nodiscard]] bool hasPicture() const noexcept { return picture_ != nullptr; }

protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private:
  void buildDrawer();
  void showCue(const core::RackRow& row, std::int64_t nowNs);
  void showDrawer(const core::RackRow& row, const core::StripSnapshot& snapshot);
  QPushButton* actionButton(QWidget* parent, const char* key, const QString& text, core::RackAction action,
                            bool lights);

  RackWidget& rack_;
  core::StripId id_;
  std::uint32_t position_;
  QString prefix_;
  QString style_;

  ElidedButton* header_ = nullptr;
  QLabel* side_ = nullptr;
  QLabel* link_ = nullptr;
  QLabel* follows_ = nullptr;
  QLabel* tally_ = nullptr;
  int tallyShown_ = -1;
  QWidget* body_ = nullptr; // thumbnail, meter and the two lines
  QWidget* pictureBox_ = nullptr;
  QLabel* pictureText_ = nullptr;
  QWidget* picture_ = nullptr;
  int pictureFps_ = 0;
  bool pictureSeen_ = false; // in view on the last tick: a row that was just added has no real geometry yet
  QElapsedTimer pictureUnseen_;
  QElapsedTimer pictureRetry_;
  QProgressBar* level_ = nullptr;
  ElidedLabel* preset_ = nullptr;
  ElidedLabel* cue_ = nullptr;
  ElidedLabel* status_ = nullptr;
  QPushButton* shuffle_ = nullptr;
  QPushButton* hold_ = nullptr;
  QPushButton* blackout_ = nullptr;
  QPushButton* more_ = nullptr;

  std::string preparing_; // the preset being prepared, and since when
  std::int64_t preparingSince_ = 0;

  // ---- Under More ----
  QWidget* drawer_ = nullptr;
  Knob fade_;
  QLabel* fadeValue_ = nullptr;
  QPushButton* take_ = nullptr;
  QPushButton* cut_ = nullptr;
  QComboBox* sideCombo_ = nullptr;
  std::array<Knob, 8> macros_;
  std::array<QPushButton*, 5> stars_{};
  int rating_ = 0;
  QComboBox* audio_ = nullptr;
  QLabel* beat_ = nullptr;
  QComboBox* auto_ = nullptr;
  QLabel* interval_ = nullptr;
  QComboBox* linkCombo_ = nullptr;
  QComboBox* followCombo_ = nullptr;
  QSpinBox* followOffset_ = nullptr;
  std::int64_t audioReadNs_ = 0;
  std::int64_t followOffsetShown_ = -1;
  std::string follow_; // what the bus says, for the offset box
};

} // namespace milkdobs::obs
