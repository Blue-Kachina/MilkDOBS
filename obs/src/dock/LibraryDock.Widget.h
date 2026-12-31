// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's widgets (docs/06 "The library"): where a cue goes, search, filters and grouping on top, the list
// (LibraryDock.List.h) or the folder names used as tags (LibraryDock.Folders.h) in the middle, and the chosen preset
// below. Qt only, no OBS, so it is built into a test and timed with a full pack. UI thread.

#pragma once

#include <QString>
#include <QWidget>
#include <array>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "dock/LibraryDock.List.h"
#include "dock/LibraryDock.Store.h"

class QAction;
class QButtonGroup;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;

namespace milkdobs::obs {

class ElidedLabel;
class FolderTagsPanel;
class PickBox;
class SearchBox;

/// Where a cue from the library goes now, in words. Empty: nowhere.
struct LibraryReach {
  int selected = 0;      ///< How many rows a cue to the selection reaches.
  QString selectedNames; ///< "1 Background, 2 Overlay".
  QString cursorName;
  bool operator==(const LibraryReach&) const = default;
};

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
    /// Keep how the library is looked at.
    std::function<void(const core::LibraryView& view)> keep;
    /// Makes the dock a window of its own, or puts it back in OBS's.
    std::function<void(bool on)> setFloating;
    std::function<void()> close;
  };

  explicit LibraryWidget(Hooks hooks, QWidget* parent = nullptr);
  ~LibraryWidget() override;
  [[nodiscard]] QSize sizeHint() const override { return {420, 720}; }

  /// Takes in what the loader finished.
  void apply(LibraryChanges changes);
  void setPlaying(LibraryPlaying playing);
  void setReach(LibraryReach reach);
  /// Whether the dock is a window of its own now.
  void setFloats(bool on);
  /// Shown for a few seconds in place of where a cue goes.
  void setMessage(const QString& message);
  void focusSearch();
  /// Enter or double-click on the chosen preset. False without one.
  bool cueCurrent();
  /// The heart of a row: a favourite, or no longer. False without that row.
  bool toggleFavourite(int row);
  /// 1-5 stars for the chosen preset; the number it already has clears them. False without one.
  bool rateCurrent(int stars);
  /// Stores what the tag box says for the preset it was filled for. False when nothing changed.
  bool commitTags();
  /// Rows are places in the result, whatever it is grouped by. Opens what the row is under.
  void selectRow(int row);
  [[nodiscard]] int rows() const;
  [[nodiscard]] std::string presetAt(int row) const;
  /// The chosen preset while the filters let it through, also when its heading is closed.
  [[nodiscard]] std::string currentPreset() const;
  [[nodiscard]] const core::LibraryModel* library() const noexcept;
  [[nodiscard]] const core::LibraryView& view() const noexcept { return view_; }
  void setGroup(core::LibraryGroup group);
  /// Search box, list and tag as in `filter`, in place of what was there. Shows the list, not the folder names.
  void setFilter(const core::PresetFilter& filter);
  /// The panel with the folder names, in place of the list.
  void showFolders(bool on);
  /// Uses a folder name as a tag, or no longer. False when there is no such folder.
  bool toggleFolder(const std::string& name);

protected:
  void resizeEvent(QResizeEvent* event) override;

private:
  QWidget* buildHeader();
  QWidget* buildFooter();
  void fillTags();
  void requery();
  void alignHeadings();
  void setFoldersOff(std::set<std::string> off);
  void updateCount();
  void updateEditor();
  void updateGroups();
  void updateStatus();

  Hooks hooks_;
  core::LibraryView view_;
  LibraryReach reach_;
  std::unique_ptr<LibraryList> list_;
  ElidedLabel* status_ = nullptr;
  QAction* floating_ = nullptr;
  QPushButton* close_ = nullptr;
  QTimer* messageOver_;
  QButtonGroup* reachButtons_ = nullptr;
  SearchBox* search_ = nullptr;
  QComboBox* which_ = nullptr;
  PickBox* tag_ = nullptr;
  QPushButton* clear_ = nullptr;
  QHBoxLayout* grouping_ = nullptr;
  QLabel* groupBy_ = nullptr; // gives way to the names after it in a narrow dock
  QButtonGroup* groups_ = nullptr;
  QPushButton* foldersButton_ = nullptr;
  QPushButton* foldAll_ = nullptr;
  LibraryHeadings* headings_ = nullptr;
  LibraryTree* tree_ = nullptr;
  FolderTagsPanel* folders_ = nullptr;
  ElidedLabel* name_ = nullptr;
  ElidedLabel* from_ = nullptr;
  QPushButton* heart_ = nullptr;
  std::array<QPushButton*, 5> stars_{};
  QLineEdit* tagEdit_ = nullptr;
  QPushButton* cue_ = nullptr;
  QString askedTag_; // setFilter's, kept in the tag box although no preset has it (or none is known yet)
  bool filling_ = false; // several filters change at once: one query, at the end
  std::string tagged_; // the preset that the tag box shows
  std::vector<std::string> tagsBefore_;
};

} // namespace milkdobs::obs
