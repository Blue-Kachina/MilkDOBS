// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/LibraryDock.List.h"

#include <QKeyEvent>
#include <QMimeData>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <algorithm>
#include <utility>

#include "dock/DockWidgets.h"
#include "milkdobs/core/RackModel.h"

namespace milkdobs::obs {

namespace {

constexpr int kRowHeight = 30;
constexpr int kGap = 6;     // between cards, as between the rack's rows
constexpr int kInset = 4;   // from a card's edge to a row
constexpr int kIndent = 18; // of a heading inside another
constexpr int kHeartZone = 32;
constexpr int kColumnPad = 6; // at each side of a column's words
constexpr int kArrow = 10;
constexpr std::size_t kFewGroups = 12; // more than this start closed: a pack has 185 folders and 700 authors
constexpr double kSmall = 0.92;
constexpr double kQuiet = 0.72; // how much of the text colour the second line of thought has

int indentOf(int depth) {
  return depth >= 2 ? 2 * kIndent : 0;
}

/// "1 + 2" out of the sources that have it.
void addNumber(QString& to, std::uint32_t number) {
  const QString text = QString::number(number);
  if (to.split(QStringLiteral(" + ")).contains(text)) {
    return;
  }
  to += (to.isEmpty() ? QString() : QStringLiteral(" + ")) + text;
}

/// Only sizes: the tree paints.
class RowHeights final : public QStyledItemDelegate {
public:
  RowHeights(QObject* parent, const LibraryList* list) : QStyledItemDelegate(parent), list_(list) {}
  [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override {
    const bool newCard = list_->isGroup(index) && !index.parent().isValid() && index.row() > 0;
    return {100, kRowHeight + (newCard ? kGap : 0)};
  }

private:
  const LibraryList* list_;
};

} // namespace

void paintCardPart(QPainter& painter, const QRect& rect, const QColor& fill, bool top, bool bottom) {
  constexpr int kRadius = 5;
  painter.save();
  painter.setClipRect(rect, Qt::IntersectClip);
  painter.setPen(Qt::NoPen);
  painter.setBrush(fill);
  painter.drawRoundedRect(rect.adjusted(0, top ? 0 : -2 * kRadius, 0, bottom ? 0 : 2 * kRadius), kRadius, kRadius);
  painter.restore();
}

// ---- LibraryList ------------------------------------------------------------------------------------------------

QModelIndex LibraryList::indexOfNode(int node) const {
  return node <= 0 ? QModelIndex{}
                   : createIndex(nodes_[static_cast<std::size_t>(node)].row, 0, static_cast<quintptr>(node));
}

QModelIndex LibraryList::index(int row, int column, const QModelIndex& parent) const {
  const Node& at = node(parent);
  return row < 0 || row >= at.count || column != 0 ? QModelIndex{} : indexOfNode(at.first + row);
}

QModelIndex LibraryList::parent(const QModelIndex& child) const {
  return child.isValid() ? indexOfNode(node(child).parent) : QModelIndex{};
}

int LibraryList::rowCount(const QModelIndex& parent) const {
  return node(parent).count;
}

QVariant LibraryList::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole && role != Qt::AccessibleTextRole)) {
    return {};
  }
  const Node& at = node(index);
  if (at.preset < 0) {
    return role == Qt::AccessibleTextRole ? text_("Group.accessible").arg(at.name).arg(at.total) : at.name;
  }
  const core::LibraryRow row = library_->row(static_cast<std::size_t>(at.preset));
  if (role == Qt::ToolTipRole) {
    QString path = qs(row.nearest);
    path.replace(QLatin1Char('/'), QStringLiteral(" / "));
    return (path.isEmpty() ? qs(row.name) : qs(row.name) + QLatin1Char('\n') + path) + QLatin1Char('\n') +
           text_("DragHelp");
  }
  if (role == Qt::DisplayRole) {
    return qs(at.authorOff ? core::splitPresetName(row.name).title : row.name);
  }
  QStringList words{qs(row.name)}; // what the row shows with colours and icons
  if (row.info.favourite) {
    words += text_("Favourite.yes");
  }
  if (row.info.rating > 0) {
    words += text_(row.info.rating == 1 ? "Group.star" : "Group.stars").arg(row.info.rating);
  }
  if (const QString on = liveOn(index); !on.isEmpty()) {
    words += text_("Live").arg(on);
  }
  if (const QString on = nextOn(index); !on.isEmpty()) {
    words += text_("Next").arg(on);
  }
  return words.join(QStringLiteral(", "));
}

Qt::ItemFlags LibraryList::flags(const QModelIndex& index) const {
  if (!index.isValid()) {
    return Qt::NoItemFlags;
  }
  return isGroup(index) ? Qt::ItemFlags(Qt::ItemIsEnabled)
                        : Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

QStringList LibraryList::mimeTypes() const {
  return {QString::fromLatin1(kPresetMimeType)};
}

QMimeData* LibraryList::mimeData(const QModelIndexList& indexes) const {
  if (indexes.isEmpty() || isGroup(indexes.front())) {
    return nullptr;
  }
  auto* data = new QMimeData;
  data->setData(QString::fromLatin1(kPresetMimeType), QByteArray::fromStdString(presetAt(indexes.front())));
  return data;
}

void LibraryList::setLibrary(std::unique_ptr<core::LibraryModel> library) {
  beginResetModel();
  library_ = std::move(library);
  shown_.clear();
  branches_.clear();
  build();
  endResetModel();
}

bool LibraryList::requery(const core::LibraryQuery& query, core::LibraryGroup group) {
  if (!library_) {
    group_ = group;
    return false;
  }
  auto shown = library_->query(query);
  auto branches = library_->group(shown, group);
  if (shown == shown_ && group == group_ && branches == branches_) {
    if (rows() > 0) {
      emit dataChanged(index(0, 0), index(rowCount() - 1, 0));
    }
    return false;
  }
  beginResetModel();
  shown_ = std::move(shown);
  branches_ = std::move(branches);
  group_ = group;
  build();
  endResetModel();
  return true;
}

QString LibraryList::headingOf(const core::LibraryBranch& branch) const {
  using Kind = core::LibraryBranch::Kind;
  switch (branch.kind) {
    case Kind::Stars:
      return text_(branch.name == "1" ? "Group.star" : "Group.stars").arg(qs(branch.name));
    case Kind::NotRated:
      return text_("Group.notrated");
    case Kind::NoAuthor:
      return text_("Group.noauthor");
    case Kind::OtherAuthors:
      return text_("Group.otherauthors");
    case Kind::NoTags:
      return text_("Group.notags");
    case Kind::NoFolder:
      return text_("Group.nofolder");
    case Kind::Named:
      break;
  }
  return qs(branch.name);
}

void LibraryList::addPresets(int parent, const std::vector<std::size_t>& presets, bool authorOff) {
  const int depth = parent == 0 ? 0 : nodes_[static_cast<std::size_t>(parent)].depth + 1;
  for (const std::size_t preset : presets) {
    Node node;
    node.parent = parent;
    node.row = nodes_[static_cast<std::size_t>(parent)].count++;
    node.depth = depth;
    node.authorOff = authorOff;
    node.preset = static_cast<std::int64_t>(preset);
    nodes_.push_back(std::move(node));
  }
}

void LibraryList::build() {
  nodes_.assign(1, Node{});
  nodes_[0].first = 1;
  if (group_ == core::LibraryGroup::None) {
    addPresets(0, shown_, false);
    placeBadges();
    return;
  }
  const auto heading = [&](int parent, const core::LibraryBranch& branch) {
    Node node;
    node.parent = parent;
    node.row = nodes_[static_cast<std::size_t>(parent)].count++;
    node.total = static_cast<int>(branch.count());
    node.depth = parent == 0 ? 0 : 1;
    node.key = branch.key;
    node.name = headingOf(branch);
    nodes_.push_back(std::move(node));
  };
  const bool byAuthor = group_ == core::LibraryGroup::Author;
  for (const auto& branch : branches_) {
    heading(0, branch);
  }
  for (std::size_t i = 0; i < branches_.size(); ++i) {
    const auto& outer = branches_[i];
    const int at = static_cast<int>(i) + 1;
    nodes_[static_cast<std::size_t>(at)].first = static_cast<int>(nodes_.size());
    for (const auto& inner : outer.inside) {
      heading(at, inner);
    }
    addPresets(at, outer.rows, byAuthor && outer.kind == core::LibraryBranch::Kind::Named);
    for (std::size_t j = 0; j < outer.inside.size(); ++j) {
      const int in = nodes_[static_cast<std::size_t>(at)].first + static_cast<int>(j);
      nodes_[static_cast<std::size_t>(in)].first = static_cast<int>(nodes_.size());
      addPresets(in, outer.inside[j].rows, false);
    }
  }
  placeBadges();
}

bool LibraryList::setPlaying(LibraryPlaying playing) {
  if (playing == playing_) {
    return false;
  }
  playing_ = std::move(playing);
  placeBadges();
  return true;
}

void LibraryList::placeBadges() {
  live_.clear();
  next_.clear();
  if (!library_ || (playing_.live.empty() && playing_.next.empty())) {
    return;
  }
  // Which presets first: the snapshot's name may have been cut off, so a long one is compared as far as it goes.
  constexpr std::size_t kLong = 120;
  std::map<std::int64_t, std::pair<QString, QString>> on;
  for (const std::size_t preset : shown_) {
    const std::string& name = library_->nameAt(preset);
    const auto same = [&](const std::string& shown) {
      return !shown.empty() && (shown == name || (shown.size() >= kLong && name.starts_with(shown)));
    };
    for (const auto& [number, shown] : playing_.live) {
      if (same(shown)) {
        addNumber(on[static_cast<std::int64_t>(preset)].first, number);
      }
    }
    for (const auto& [number, shown] : playing_.next) {
      if (same(shown)) {
        addNumber(on[static_cast<std::int64_t>(preset)].second, number);
      }
    }
  }
  if (on.empty()) {
    return;
  }
  const auto up = [&](std::map<int, QString>& to, int node, const QString& numbers) {
    for (; node > 0 && !numbers.isEmpty(); node = nodes_[static_cast<std::size_t>(node)].parent) {
      for (const QString& number : numbers.split(QStringLiteral(" + "))) {
        addNumber(to[node], number.toUInt());
      }
    }
  };
  for (std::size_t i = 1; i < nodes_.size(); ++i) {
    if (nodes_[i].preset < 0) {
      continue;
    }
    if (const auto it = on.find(nodes_[i].preset); it != on.end()) {
      up(live_, static_cast<int>(i), it->second.first);
      up(next_, static_cast<int>(i), it->second.second);
    }
  }
}

std::string LibraryList::presetAt(int row) const {
  return row >= 0 && row < rows() ? library_->idAt(shown_[static_cast<std::size_t>(row)]) : std::string{};
}

int LibraryList::rowOf(const std::string& preset) const {
  for (int row = 0; !preset.empty() && row < rows(); ++row) {
    if (library_->idAt(shown_[static_cast<std::size_t>(row)]) == preset) {
      return row;
    }
  }
  return -1;
}

core::LibraryRow LibraryList::rowAt(int row) const {
  return row >= 0 && row < rows() ? library_->row(shown_[static_cast<std::size_t>(row)]) : core::LibraryRow{};
}

QModelIndex LibraryList::indexOf(int row, const std::string& key) const {
  if (row < 0 || row >= rows()) {
    return {};
  }
  const auto preset = static_cast<std::int64_t>(shown_[static_cast<std::size_t>(row)]);
  int found = 0;
  for (std::size_t i = 1; i < nodes_.size(); ++i) {
    if (nodes_[i].preset != preset) {
      continue;
    }
    if (nodes_[static_cast<std::size_t>(nodes_[i].parent)].key == key) {
      return indexOfNode(static_cast<int>(i));
    }
    found = found == 0 ? static_cast<int>(i) : found;
  }
  return indexOfNode(found);
}

bool LibraryList::isGroup(const QModelIndex& index) const {
  return index.isValid() && node(index).preset < 0;
}
core::LibraryRow LibraryList::presetRow(const QModelIndex& index) const {
  return !index.isValid() || isGroup(index) ? core::LibraryRow{}
                                            : library_->row(static_cast<std::size_t>(node(index).preset));
}
std::string LibraryList::presetAt(const QModelIndex& index) const {
  return presetRow(index).id;
}
int LibraryList::depth(const QModelIndex& index) const {
  return node(index).depth;
}
int LibraryList::groupSize(const QModelIndex& index) const {
  return node(index).total;
}
std::string LibraryList::groupKey(const QModelIndex& index) const {
  return node(index).key;
}
QString LibraryList::liveOn(const QModelIndex& index) const {
  const auto it = live_.find(static_cast<int>(index.internalId()));
  return it == live_.end() ? QString() : it->second;
}
QString LibraryList::nextOn(const QModelIndex& index) const {
  const auto it = next_.find(static_cast<int>(index.internalId()));
  return it == next_.end() ? QString() : it->second;
}

std::vector<QModelIndex> LibraryList::groups(bool inner) const {
  std::vector<QModelIndex> out;
  for (std::size_t i = 1; i < nodes_.size(); ++i) {
    const Node& at = nodes_[i];
    if (at.preset >= 0) {
      continue;
    }
    const bool holdsGroups = at.count > 0 && nodes_[static_cast<std::size_t>(at.first)].preset < 0;
    if (!inner || !holdsGroups) {
      out.push_back(indexOfNode(static_cast<int>(i)));
    }
  }
  return out;
}

// ---- LibraryTree ------------------------------------------------------------------------------------------------

LibraryHeadings::LibraryHeadings(QWidget* parent,
                                 std::function<QString(const char*)> text,
                                 std::function<void()> changed)
    : QWidget(parent), text_(std::move(text)) {
  auto* line = new QHBoxLayout(this);
  line->setContentsMargins(kInset, 0, kInset, 0);
  line->setSpacing(0);
  constexpr std::array kSorts{core::LibrarySort::Name, core::LibrarySort::Rating, core::LibrarySort::PrepareTime};
  for (std::size_t i = 0; i < kSorts.size(); ++i) {
    const auto sort = kSorts[i];
    const std::string name(core::librarySortName(sort));
    const bool first = i == 0;
    auto* button = makeButton(this,
                              QStringLiteral("library.sort.") + qs(name),
                              text_(("Sort." + name).c_str()),
                              text_(("Sort." + name + ".Help").c_str()),
                              true);
    setLook(button, {.height = kMinTarget, .plain = true, .flat = true, .pad = kColumnPad - 1});
    // Words over what they name: the presets' names begin after the hearts, the numbers end at the right.
    button->setStyleSheet(button->styleSheet() +
                          QStringLiteral(" QPushButton { text-align: %1; } QPushButton:checked { color: "
                                         "palette(window-text); }")
                              .arg(first ? QStringLiteral("left") : QStringLiteral("right")));
    if (first) {
      line->addSpacing(kHeartZone + 2 - kColumnPad);
      button->setLayoutDirection(Qt::RightToLeft); // the arrow comes after the word
      button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }
    line->addWidget(button);
    if (first) {
      line->addStretch(1);
    }
    connect(button, &QPushButton::clicked, this, [this, sort, changed] {
      reversed_ = sort == sort_ && !reversed_;
      sort_ = sort;
      showOrder();
      changed();
    });
    headings_[i] = {sort, button};
  }
  showOrder();
}

void LibraryHeadings::showOrder() {
  for (const auto& [sort, button] : headings_) {
    const std::string name = "Sort." + std::string(core::librarySortName(sort));
    const bool on = sort == sort_ && !fixed_;
    const QString order = text_((name + (reversed_ ? ".reversed" : ".on")).c_str());
    button->setChecked(on);
    // Not with :checked: Qt then draws bold words in the room that plain ones need.
    const QString bold = QStringLiteral(" QPushButton { font-weight: bold; }");
    QString sheet = button->styleSheet().remove(bold);
    button->setStyleSheet(on ? sheet + bold : sheet);
    button->setEnabled(!fixed_);
    button->setAccessibleDescription(on ? order : QString());
    button->setToolTip(fixed_ ? text_("Sort.recent")
                              : text_((name + ".Help").c_str()) + (on ? QLatin1Char('\n') + order : QString()));
    // Up: from little to much, or from A to Z.
    const bool up = (sort == core::LibrarySort::Rating) == reversed_;
    if (on) {
      setGlyph(button, up ? Glyph::ArrowUp : Glyph::ArrowDown, kArrow);
      button->setIconSize({kArrow, kArrow});
    } else {
      button->setIcon({});
    }
  }
}

void LibraryHeadings::setFixedOrder(bool on) {
  if (on != fixed_) {
    fixed_ = on;
    showOrder();
  }
}

LibraryColumns LibraryHeadings::columns() const {
  const auto width = [this](const Heading& heading, const QString& widest) {
    QFont bold = heading.button->font();
    bold.setBold(true);
    const int words = QFontMetrics(bold).horizontalAdvance(heading.button->text()) + kArrow + 10;
    return std::max(words, fontMetrics().horizontalAdvance(widest)) + 2 * kColumnPad;
  };
  return {width(headings_[1], {}), width(headings_[2], text_("Ms").arg(8888))};
}

void LibraryHeadings::align(int right) {
  const LibraryColumns wide = columns();
  headings_[1].button->setFixedWidth(wide.rating);
  headings_[2].button->setFixedWidth(wide.speed);
  layout()->setContentsMargins(kInset, 0, kInset + right, 0);
  layout()->activate(); // with the list, not a moment after it
}

LibraryTree::LibraryTree(QWidget* parent, LibraryList* list, std::function<QString(const char*)> text, Hooks hooks)
    : QTreeView(parent), list_(list), text_(std::move(text)), hooks_(std::move(hooks)) {
  setModel(list);
  setItemDelegate(new RowHeights(this, list));
  setHeaderHidden(true);
  setRootIsDecorated(false);
  setIndentation(0);
  setExpandsOnDoubleClick(false);
  setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setSelectionMode(QAbstractItemView::SingleSelection);
  setDragEnabled(true);
  setDragDropMode(QAbstractItemView::DragOnly);
  setFrameShape(QFrame::NoFrame);
  setMouseTracking(true);
  setStyleSheet(QStringLiteral("QTreeView { background-color: palette(window); border: none; padding: 0px; }"));
  connect(this, &QTreeView::expanded, this, [this](const QModelIndex& index) { remember(index, true); });
  connect(this, &QTreeView::collapsed, this, [this](const QModelIndex& index) { remember(index, false); });
}

void LibraryTree::remember(const QModelIndex& index, bool open) {
  if (applying_) {
    return;
  }
  if (!searching_) { // a search opens everything for a while; what is closed then is not meant for later
    open_[list_->groupKey(index)] = open;
  }
  viewport()->update(); // the last row of a card has its round corners
  hooks_.opened();
}

bool LibraryTree::opensByDefault(const QModelIndex& index, std::size_t innerGroups) const {
  const bool holdsGroups = list_->isGroup(list_->index(0, 0, index));
  return holdsGroups || innerGroups <= kFewGroups;
}

void LibraryTree::showAgain(bool searching) {
  searching_ = searching;
  setUniformRowHeights(list_->group() == core::LibraryGroup::None); // the view then never measures 10 000 rows
  applying_ = true;
  const std::size_t innerGroups = list_->groups(true).size();
  for (const QModelIndex& index : list_->groups(false)) {
    bool open = true;
    if (!searching) {
      const auto it = open_.find(list_->groupKey(index));
      open = it != open_.end() ? it->second : opensByDefault(index, innerGroups);
    }
    setExpanded(index, open);
  }
  applying_ = false;
  hooks_.opened();
}

bool LibraryTree::anyOpen() const {
  const auto groups = list_->groups(true);
  return std::any_of(groups.begin(), groups.end(), [this](const QModelIndex& index) { return isExpanded(index); });
}

void LibraryTree::openAll(bool open) {
  applying_ = true;
  scheduleDelayedItemsLayout(); // one layout at the end, not one for each of 700 authors
  for (const QModelIndex& index : list_->groups(!open)) { // closing leaves the inner folders in sight
    setExpanded(index, open);
    if (!searching_) {
      open_[list_->groupKey(index)] = open;
    }
  }
  applying_ = false;
  hooks_.opened();
}

void LibraryTree::setChosen(const std::string& preset) {
  if (preset != chosen_) {
    chosen_ = preset;
    viewport()->update();
  }
}

void LibraryTree::selectRow(int row) {
  const QModelIndex index = list_->indexOf(row, currentGroup_);
  if (!index.isValid()) {
    return;
  }
  for (QModelIndex up = index.parent(); up.isValid(); up = up.parent()) {
    setExpanded(up, true);
  }
  setCurrentIndex(index);
}

void LibraryTree::restoreCurrent() {
  const QModelIndex index = list_->indexOf(list_->rowOf(chosen_), currentGroup_);
  if (!index.isValid()) {
    return;
  }
  for (QModelIndex up = index.parent(); up.isValid(); up = up.parent()) {
    if (!isExpanded(up)) {
      return; // going there would open it
    }
  }
  setCurrentIndex(index);
}

void LibraryTree::currentChanged(const QModelIndex& current, const QModelIndex& previous) {
  QTreeView::currentChanged(current, previous);
  viewport()->update();
  if (current.isValid() && !list_->isGroup(current)) {
    currentGroup_ = list_->groupKey(current.parent());
    setChosen(list_->presetAt(current));
    hooks_.choose(chosen_);
  }
}

QRect LibraryTree::heartRect(const QModelIndex& index) const {
  const QRect row = visualRect(index);
  return {kInset + indentOf(list_->depth(index)), row.top(), kHeartZone, row.height()};
}

void LibraryTree::drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
  const QPalette colours = parentWidget()->palette(); // the style sheet puts the window's colour in our own
  const QColor base = colours.color(QPalette::Base);
  const QColor ink = colours.color(QPalette::WindowText);
  const bool group = list_->isGroup(index);
  const int depth = list_->depth(index);
  const auto startsCard = [this](const QModelIndex& at) {
    return !at.parent().isValid() && (list_->isGroup(at) || at.row() == 0);
  };
  QRect card = option.rect;
  if (group && depth == 0 && index.row() > 0) {
    card.setTop(card.top() + kGap);
  }
  const QModelIndex below = indexBelow(index);
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  paintCardPart(*painter, card, base, startsCard(index), !below.isValid() || startsCard(below));

  const QRect face = card.adjusted(kInset, 0, -kInset, 0);
  const std::string preset = group ? std::string{} : list_->presetAt(index);
  const bool chosen = !group && !preset.empty() && preset == chosen_;
  const bool focused = hasFocus() && index == currentIndex();
  if (chosen) {
    painter->setPen(Qt::NoPen);
    painter->setBrush(colours.color(QPalette::Highlight));
    painter->drawRoundedRect(face, 4, 4);
  }
  if (focused || (!chosen && index == hover_)) {
    painter->setPen(QPen(focused ? ink : mix(base, ink, 0.25), 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(face).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
  }
  const QColor text = chosen ? colours.color(QPalette::HighlightedText) : ink;
  const QColor quiet = chosen ? text : mix(base, ink, kQuiet);
  const auto icon = [&](Glyph glyph, int x, int size, const QColor& colour, bool filled) {
    drawGlyph(painter, glyph, QRectF(x, card.center().y() + 1 - size / 2.0, size, size), colour, filled);
  };
  QFont plain = font();
  QFont small = plain;
  small.setPointSizeF(small.pointSizeF() > 0 ? small.pointSizeF() * kSmall : small.pointSizeF());
  QFont strong = plain;
  strong.setBold(true);

  // From the right: what there is of it.
  int right = face.right() - 7;
  const auto fromRight = [&](const QString& words, const QColor& colour) {
    painter->setFont(small);
    painter->setPen(colour);
    const int width = QFontMetrics(small).horizontalAdvance(words);
    painter->drawText(
        QRect(right - width, card.top(), width, card.height()), Qt::AlignRight | Qt::AlignVCenter, words);
    right -= width;
  };
  const auto badge = [&](const QString& words, const char* fill, const QColor& colour, bool bold) {
    QFont font = small;
    font.setBold(bold);
    const int width = QFontMetrics(font).horizontalAdvance(words) + 10;
    const QRect tag(right - width, card.center().y() - 8, width, 18);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(QLatin1String(fill)));
    painter->drawRoundedRect(tag, 3, 3);
    painter->setFont(font);
    painter->setPen(colour);
    painter->drawText(tag, Qt::AlignCenter, words);
    right -= width + 6;
  };
  const auto badges = [&] {
    if (const QString on = list_->liveOn(index); !on.isEmpty()) {
      badge(text_("Live").arg(on), kTally, Qt::white, true);
    }
    if (const QString on = list_->nextOn(index); !on.isEmpty()) {
      badge(text_("Next").arg(on), kReady, QColor(QLatin1String(kInk)), false);
    }
  };
  int left = face.left();
  if (group) {
    const bool open = isExpanded(index);
    left += 6 + depth * kIndent;
    icon(open ? Glyph::ArrowDown : Glyph::ArrowRight, left, 12, quiet, false);
    left += 22;
    fromRight(QString::number(list_->groupSize(index)), quiet);
    right -= 8;
    if (!open) {
      badges(); // open, the rows have them
    }
  } else {
    const core::LibraryRow row = list_->presetRow(index);
    left += indentOf(depth);
    icon(Glyph::Heart, left + 8, 14, row.info.favourite ? text : quiet, row.info.favourite);
    left += kHeartZone + 2;
    // Under their headings, whether there is something to say or not.
    const int end = face.right() + 1;
    if (row.lastPrepareMs) {
      right = end - kColumnPad;
      fromRight(text_("Ms").arg(static_cast<int>(*row.lastPrepareMs + 0.5F)), quiet);
    }
    if (row.info.rating > 0) {
      right = end - columns_.speed - kColumnPad;
      fromRight(QString::number(row.info.rating), quiet);
      icon(Glyph::Star, right - 15, 12, quiet, true);
    }
    right = end - columns_.speed - columns_.rating;
    badges();
  }
  const QFont& face_ = chosen || (group && depth == 0) ? strong : plain;
  painter->setFont(face_);
  painter->setPen(text);
  const QRect room(left, card.top(), std::max(0, right - left), card.height());
  painter->drawText(room,
                    Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                    QFontMetrics(face_).elidedText(index.data().toString(), Qt::ElideRight, room.width()));
  painter->restore();
}

void LibraryTree::setColumns(const LibraryColumns& columns) {
  if (columns != columns_) {
    columns_ = columns;
    viewport()->update();
  }
}

void LibraryTree::resizeEvent(QResizeEvent* event) {
  QTreeView::resizeEvent(event);
  if (hooks_.resized) {
    hooks_.resized();
  }
}

bool LibraryTree::pressedSpecial(QMouseEvent* event) {
  const QModelIndex index = indexAt(event->position().toPoint());
  if (event->button() != Qt::LeftButton || !index.isValid()) {
    return false;
  }
  if (list_->isGroup(index)) {
    toggle(index);
  } else if (heartRect(index).contains(event->position().toPoint())) {
    const std::string preset = list_->presetAt(index);
    hooks_.heart(preset);
  } else {
    return false;
  }
  swallow_ = true;
  event->accept();
  return true;
}

void LibraryTree::mousePressEvent(QMouseEvent* event) {
  if (!pressedSpecial(event)) {
    QTreeView::mousePressEvent(event);
  }
}

void LibraryTree::mouseDoubleClickEvent(QMouseEvent* event) {
  if (pressedSpecial(event)) { // two quick clicks on a heart must not cue
    return;
  }
  QTreeView::mouseDoubleClickEvent(event);
  if (event->button() == Qt::LeftButton && indexAt(event->position().toPoint()).isValid()) {
    hooks_.cue();
  }
}

void LibraryTree::mouseMoveEvent(QMouseEvent* event) {
  setHover(indexAt(event->position().toPoint()));
  if (!swallow_) {
    QTreeView::mouseMoveEvent(event);
  }
}

void LibraryTree::mouseReleaseEvent(QMouseEvent* event) {
  if (std::exchange(swallow_, false)) {
    event->accept();
    return;
  }
  QTreeView::mouseReleaseEvent(event);
}

bool LibraryTree::viewportEvent(QEvent* event) {
  if (event->type() == QEvent::Leave) {
    setHover({});
  }
  return QTreeView::viewportEvent(event);
}

void LibraryTree::setHover(const QModelIndex& index) {
  if (hover_ != index) {
    hover_ = index;
    viewport()->update();
  }
}

void LibraryTree::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
    if (list_->isGroup(currentIndex())) {
      toggle(currentIndex());
    } else {
      hooks_.cue();
    }
    event->accept();
    return;
  }
  QTreeView::keyPressEvent(event);
}

} // namespace milkdobs::obs
