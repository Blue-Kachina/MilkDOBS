// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's list (docs/06 "The library"): presets under headings that open and close, or one flat list. It
// paints its own rows, in the rack's look. Qt only, no OBS. UI thread.

#pragma once

#include <QAbstractItemModel>
#include <QPersistentModelIndex>
#include <QTreeView>
#include <QWidget>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "milkdobs/core/LibraryModel.h"

class QPushButton;

namespace milkdobs::obs {

/// What a drag from the list carries: the preset id as UTF-8. A rack row that takes it cues it.
inline constexpr const char* kPresetMimeType = "application/x-milkdobs-preset";

/// What the sources show and have cued: each one's number in the rack, and the preset's name as the snapshot has it
/// (cut off at its size). Presets are told apart by file name, as their ratings are.
struct LibraryPlaying {
  std::vector<std::pair<std::uint32_t, std::string>> live;
  std::vector<std::pair<std::uint32_t, std::string>> next;
  bool operator==(const LibraryPlaying&) const = default;
};

/// A piece of a card that is painted row by row.
void paintCardPart(QPainter& painter, const QRect& rect, const QColor& fill, bool top, bool bottom);

/// The query's result as a tree. "Row" numbers are places in that result, whatever the grouping.
class LibraryList final : public QAbstractItemModel {
public:
  explicit LibraryList(std::function<QString(const char*)> text) : text_(std::move(text)) {}

  // ---- Qt
  [[nodiscard]] QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
  [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;
  using QObject::parent;
  [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
  [[nodiscard]] int columnCount(const QModelIndex&) const override { return 1; }
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
  [[nodiscard]] QStringList mimeTypes() const override;
  [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
  [[nodiscard]] Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }

  // ---- The library
  [[nodiscard]] core::LibraryModel* library() const noexcept { return library_.get(); }
  void setLibrary(std::unique_ptr<core::LibraryModel> library);
  /// Runs the query again. True when rows or headings changed; otherwise only their contents may have.
  bool requery(const core::LibraryQuery& query, core::LibraryGroup group);
  /// True when a badge changed.
  bool setPlaying(LibraryPlaying playing);
  [[nodiscard]] core::LibraryGroup group() const noexcept { return group_; }

  // ---- By row
  [[nodiscard]] int rows() const noexcept { return static_cast<int>(shown_.size()); }
  [[nodiscard]] std::string presetAt(int row) const;
  [[nodiscard]] int rowOf(const std::string& preset) const;
  [[nodiscard]] core::LibraryRow rowAt(int row) const;
  /// Under the heading `key` when it is there too (a preset can be under several tags).
  [[nodiscard]] QModelIndex indexOf(int row, const std::string& key = {}) const;

  // ---- By index
  [[nodiscard]] bool isGroup(const QModelIndex& index) const;
  [[nodiscard]] core::LibraryRow presetRow(const QModelIndex& index) const;
  [[nodiscard]] std::string presetAt(const QModelIndex& index) const;
  [[nodiscard]] int depth(const QModelIndex& index) const;
  [[nodiscard]] int groupSize(const QModelIndex& index) const;
  [[nodiscard]] std::string groupKey(const QModelIndex& index) const;
  /// "1 + 2": the sources that show it, or that have it up next. For a heading: anything under it.
  [[nodiscard]] QString liveOn(const QModelIndex& index) const;
  [[nodiscard]] QString nextOn(const QModelIndex& index) const;
  /// Every heading. `inner`: those that hold presets themselves.
  [[nodiscard]] std::vector<QModelIndex> groups(bool inner) const;

private:
  struct Node {
    int parent = 0;
    int row = 0;
    int first = 0; // its children are nodes first .. first + count - 1
    int count = 0;
    int total = 0; // presets under it
    int depth = 0;
    bool authorOff = false; // the heading names the author already
    std::int64_t preset = -1; // index in the library, or -1: a heading
    std::string key;
    QString name;
  };
  [[nodiscard]] const Node& node(const QModelIndex& index) const {
    return nodes_[index.isValid() ? index.internalId() : 0];
  }
  [[nodiscard]] QModelIndex indexOfNode(int node) const;
  [[nodiscard]] QString headingOf(const core::LibraryBranch& branch) const;
  void build();
  void addPresets(int parent, const std::vector<std::size_t>& presets, bool authorOff);
  void placeBadges();

  std::function<QString(const char*)> text_;
  std::unique_ptr<core::LibraryModel> library_;
  std::vector<std::size_t> shown_;
  std::vector<core::LibraryBranch> branches_;
  std::vector<Node> nodes_{Node{}}; // [0] is the root
  core::LibraryGroup group_ = core::LibraryGroup::None;
  LibraryPlaying playing_;
  std::map<int, QString> live_; // by node
  std::map<int, QString> next_;
};

/// How wide the columns after the name are.
struct LibraryColumns {
  int rating = 0;
  int speed = 0;
  bool operator==(const LibraryColumns&) const = default;
};

/// The names of the columns, above the list. A click sorts by that one; a click on the one it is sorted by turns it
/// round.
class LibraryHeadings final : public QWidget {
public:
  LibraryHeadings(QWidget* parent, std::function<QString(const char*)> text, std::function<void()> changed);
  [[nodiscard]] core::LibrarySort sort() const noexcept { return sort_; }
  [[nodiscard]] bool reversed() const noexcept { return reversed_; }
  /// The list has an order of its own (Recent), so there is nothing to choose.
  void setFixedOrder(bool on);
  [[nodiscard]] LibraryColumns columns() const;
  /// `right`: what the list keeps free at its right, for the scroll bar.
  void align(int right);

private:
  struct Heading {
    core::LibrarySort sort;
    QPushButton* button;
  };
  void showOrder();
  std::function<QString(const char*)> text_;
  std::array<Heading, 3> headings_{};
  core::LibrarySort sort_ = core::LibrarySort::Name;
  bool reversed_ = false;
  bool fixed_ = false;
};

class LibraryTree final : public QTreeView {
public:
  struct Hooks {
    std::function<void(const std::string& preset)> choose; ///< Clicked, or reached with the keyboard.
    std::function<void(const std::string& preset)> heart;
    std::function<void()> cue; ///< Double-click or Enter on a preset.
    std::function<void()> opened; ///< A heading was opened or closed.
    std::function<void()> resized; ///< Also when the scroll bar comes or goes.
  };
  LibraryTree(QWidget* parent, LibraryList* list, std::function<QString(const char*)> text, Hooks hooks);

  /// After requery() said that something changed. While searching every heading is open at first.
  void showAgain(bool searching);
  void setChosen(const std::string& preset);
  [[nodiscard]] const std::string& chosen() const noexcept { return chosen_; }
  /// Makes the preset at `row` the chosen one, and opens what it is under.
  void selectRow(int row);
  /// After a reset: puts the keyboard's place back on the chosen preset, unless its heading is closed.
  void restoreCurrent();

  [[nodiscard]] bool anyOpen() const;
  void openAll(bool open);
  void toggle(const QModelIndex& index) { setExpanded(index, !isExpanded(index)); }
  /// Where a preset's heart is, in the viewport.
  [[nodiscard]] QRect heartRect(const QModelIndex& index) const;
  void setColumns(const LibraryColumns& columns);

protected:
  void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  void drawBranches(QPainter*, const QRect&, const QModelIndex&) const override {}
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  bool viewportEvent(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;
  void resizeEvent(QResizeEvent* event) override;

private:
  [[nodiscard]] bool opensByDefault(const QModelIndex& index, std::size_t innerGroups) const;
  /// A press on a heading or a heart: it must not select or start a drag.
  bool pressedSpecial(QMouseEvent* event);
  void setHover(const QModelIndex& index);
  void remember(const QModelIndex& index, bool open);

  LibraryList* list_;
  std::function<QString(const char*)> text_;
  Hooks hooks_;
  std::string chosen_;
  std::string currentGroup_; // the heading the chosen preset was chosen under
  std::map<std::string, bool> open_; // by key: what the user did
  bool searching_ = false;
  bool applying_ = false;
  bool swallow_ = false;
  LibraryColumns columns_;
  QPersistentModelIndex hover_;
};

} // namespace milkdobs::obs
