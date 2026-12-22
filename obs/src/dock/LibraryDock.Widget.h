// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's widgets (docs/06): search, tabs, tag filter, sort, the list and its drag. Qt
// only, no OBS, so it is built into a test and timed with a full pack. UI thread.

#pragma once

#include <QString>
#include <QWidget>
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
  void selectRow(int row);
  [[nodiscard]] int rows() const;
  [[nodiscard]] std::string presetAt(int row) const;
  [[nodiscard]] std::string currentPreset() const;
  [[nodiscard]] const core::LibraryModel* library() const noexcept;

private:
  void buildTagMenu();
  void requery(bool newModel);
  void updateCount();

  Hooks hooks_;
  QLineEdit* search_;
  QTabBar* tabs_;
  QToolButton* tags_;
  QButtonGroup* reach_;
  QComboBox* sort_;
  QTreeView* view_;
  QLabel* count_;
  QLabel* message_;
  std::unique_ptr<LibraryList> list_;
  std::vector<std::string> tagFilter_;
};

} // namespace milkdobs::obs
