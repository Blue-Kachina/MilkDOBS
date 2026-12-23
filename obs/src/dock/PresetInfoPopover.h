// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// What is known about one preset, and the user's own marks on it: favourite, stars and tags (docs/06 "About a preset").
// It stays with the preset it was opened for: a take while it is open cannot send a rating to another one.

#pragma once

#include <array>
#include <string>
#include <vector>

#include "dock/DockHost.h"
#include "dock/DockWidgets.h"

class QLabel;
class QLineEdit;

namespace milkdobs::obs {

class RackWidget;

class PresetInfoPopover final : public Card {
public:
  explicit PresetInfoPopover(RackWidget& rack);

  /// `macros`: what the eight knobs do in this preset. `quiet`: filled and usable, but not put on the desktop (tests).
  void openFor(const core::StripId& strip,
               const PresetFacts& facts,
               const std::array<std::string, 8>& macros,
               const QWidget& beside,
               bool quiet);
  [[nodiscard]] bool isOpen() const { return quiet_ || isVisible(); }
  [[nodiscard]] const std::string& preset() const noexcept { return preset_; }
  /// What is stored now. Cheap: the refresh timer calls it while the popover is open.
  void refresh();
  void dismiss();

protected:
  void hideEvent(QHideEvent* event) override;

private:
  void show(const PresetFacts& facts);
  void commitTags();

  RackWidget& rack_;
  core::StripId strip_;
  std::string preset_;
  bool quiet_ = false;
  bool favourite_ = false;
  int rating_ = 0;
  std::vector<std::string> tagsBefore_; // what the box was filled with

  QLabel* title_ = nullptr;
  QLabel* gone_ = nullptr;
  ElidedLabel* author_ = nullptr;
  ElidedLabel* folder_ = nullptr;
  ElidedLabel* folderTags_ = nullptr;
  ElidedLabel* type_ = nullptr;
  QLabel* macros_ = nullptr;
  ElidedLabel* prepared_ = nullptr;
  ElidedLabel* path_ = nullptr;
  QPushButton* heart_ = nullptr;
  std::array<QPushButton*, 5> stars_{};
  QLineEdit* tags_ = nullptr;
};

} // namespace milkdobs::obs
