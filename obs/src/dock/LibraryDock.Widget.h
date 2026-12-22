// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's widgets (docs/06): search, tabs, tag filter, sort, the list and its drag. Qt
// only, no OBS, so it is built into a test and timed with a full pack. UI thread.

#pragma once

#include <QString>
#include <QWidget>
#include <array>
#include <functional>
#include <memory>
#include <string>

#include "dock/LibraryDock.Store.h"

class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QTabBar;
class QToolButton;
class QTreeView;

namespace milkdobs::obs {

/// What a drag from the list carries: the preset id as UTF-8. A rack row that takes it cues it.
inline constexpr const char* kPresetMimeType = "application/x-milkdobs-preset";

class LibraryList; // the item model

class LibraryWidget final : public QWidget {
public:
  struct Hooks {
    /// The words for `MilkDOBS.Library.<key>`.
    std::function<QString(const char* key)> text;
    /// Cue `preset` into the selected rows, or the row under the cursor. Returns what to say about
    /// it.
    std::function<QString(const std::string& preset, bool underCursor)> cue;
    /// Send a change to a preset's favourite mark, stars or tags. False when it was refused.
    std::function<bool(const core::Command& command)> edit;
  };

  explicit LibraryWidget(Hooks hooks, QWidget* parent = nullptr);
  ~LibraryWidget() override;
  [[nodiscard]] QSize sizeHint() const override { return {560, 320}; }

  /// Takes in what the loader finished.
  void apply(LibraryChanges changes);
  void setMessage(const QString& message);
  void focusSearch();
  /// Enter or double-click on the current row. False without one.
  bool cueCurrent();
  /// The heart of a row: a favourite, or no longer. False without that row.
  bool toggleFavourite(int row);
  /// 1-5 stars for the current row; the number it already has clears them. False without a row.
  bool rateCurrent(int stars);
  /// Stores what the tag box says for the preset it was filled for. False when nothing changed.
  bool commitTags();
  void selectRow(int row);
  [[nodiscard]] int rows() const;
  [[nodiscard]] std::string presetAt(int row) const;
  [[nodiscard]] std::string currentPreset() const;
  [[nodiscard]] const core::LibraryModel* library() const noexcept;

private:
  void buildTagMenu();
  void requery(bool newModel);
  void updateCount();
  void updateEditor();

  Hooks hooks_;
  QLineEdit* search_;
  QTabBar* tabs_;
  QToolButton* tags_;
  QToolButton* heart_;
  std::array<QToolButton*, 5> stars_{};
  QLineEdit* tagEdit_;
  std::string tagged_; // the preset that the tag box shows
  std::vector<std::string> tagsBefore_;
  QButtonGroup* reach_;
  QComboBox* sort_;
  QTreeView* view_;
  QLabel* count_;
  QLabel* message_;
  std::unique_ptr<LibraryList> list_;
  std::vector<std::string> tagFilter_;
};

} // namespace milkdobs::obs
