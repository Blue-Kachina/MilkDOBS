// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/LibraryDock.Folders.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QShortcut>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <utility>

#include "dock/DockWidgets.h"
#include "dock/LibraryDock.List.h"

namespace milkdobs::obs {

namespace {

constexpr int kRowHeight = 32;
constexpr int kGap = 6;
constexpr int kNameRole = Qt::UserRole;      // lower case
constexpr int kInnerRole = Qt::UserRole + 1; // a folder inside another
constexpr int kCountRole = Qt::UserRole + 2;

/// A mark, the name and how many presets have it. The whole row is the target, not the mark alone.
class FolderRow final : public QStyledItemDelegate {
public:
  explicit FolderRow(QListWidget* list) : QStyledItemDelegate(list), list_(list), mark_(new QCheckBox(list)) {
    mark_->hide(); // only lends its look: OBS's themes draw check boxes, not marks in lists
  }
  [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override {
    return {100, kRowHeight + (startsCard(index) && index.row() > 0 ? kGap : 0)};
  }
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const QPalette colours = list_->parentWidget()->palette(); // the style sheet changes the list's own
    const QColor base = colours.color(QPalette::Base);
    const QColor ink = colours.color(QPalette::WindowText);
    const bool inner = index.data(kInnerRole).toBool();
    const bool on = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
    QRect card = option.rect;
    if (startsCard(index) && index.row() > 0) {
      card.setTop(card.top() + kGap);
    }
    const QModelIndex below = index.sibling(index.row() + 1, 0);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    paintCardPart(*painter, card, base, startsCard(index), !below.isValid() || startsCard(below));
    const QRect face = card.adjusted(4, 0, -4, 0);
    const bool focused = list_->hasFocus() && index == list_->currentIndex();
    if (focused || (option.state & QStyle::State_MouseOver) != 0) {
      painter->setPen(QPen(focused ? ink : mix(base, ink, 0.25), 1));
      painter->drawRoundedRect(QRectF(face).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    }
    int left = face.left() + (inner ? 32 : 6);
    QStyleOptionButton mark;
    mark.initFrom(mark_);
    const int size = list_->style()->pixelMetric(QStyle::PM_IndicatorWidth, &mark, mark_);
    mark.rect = QRect(left, card.center().y() + 1 - size / 2, size, size);
    mark.state = QStyle::State_Enabled | (on ? QStyle::State_On : QStyle::State_Off);
    list_->style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &mark, painter, mark_);
    left += size + 10;
    const QColor quiet = mix(base, ink, 0.72);
    painter->setPen(quiet);
    const QString count = index.data(kCountRole).toString();
    const int right = face.right() - 7;
    const int width = option.fontMetrics.horizontalAdvance(count);
    painter->drawText(QRect(right - width, card.top(), width, card.height()), Qt::AlignRight | Qt::AlignVCenter, count);
    QFont font = list_->font();
    font.setBold(!inner);
    painter->setFont(font);
    painter->setPen(on ? ink : quiet);
    const int room = right - width - 8 - left;
    painter->drawText(QRect(left, card.top(), room, card.height()),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(font).elidedText(index.data(kNameRole).toString(), Qt::ElideRight, room));
    painter->restore();
  }

private:
  static bool startsCard(const QModelIndex& index) { return !index.data(kInnerRole).toBool(); }

  QListWidget* list_;
  QCheckBox* mark_;
};

} // namespace

FolderTagsPanel::FolderTagsPanel(QWidget* parent, Hooks hooks) : QWidget(parent), hooks_(std::move(hooks)) {
  const auto& text = hooks_.text;
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(0, 0, 0, 0);
  all->setSpacing(kGap);
  auto* card = new Card(this, Card::Fill::Open);
  auto* words = new QVBoxLayout(card);
  words->setContentsMargins(10, 8, 8, 8);
  words->setSpacing(6);
  auto* line = new QHBoxLayout;
  line->setSpacing(6);
  auto* title = new ElidedLabel(card);
  title->setStyleSheet(QStringLiteral("font-weight: bold;"));
  title->setLine(text("Folders.Title"));
  line->addWidget(title, 1);
  auto* every = makeButton(card, QStringLiteral("library.folders.all"), text("Folders.all"), text("Folders.all.Help"));
  auto* none = makeButton(card, QStringLiteral("library.folders.none"), text("Folders.none"), text("Folders.none.Help"));
  auto* done = makeButton(card, QStringLiteral("library.folders.done"), text("Folders.done"), text("Folders.done.Help"));
  for (auto* button : {every, none, done}) {
    setLook(button, {.height = kMinTarget, .primary = button == done});
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->setMinimumWidth(52);
    line->addWidget(button);
  }
  words->addLayout(line);
  auto* help = new QLabel(text("Folders.Help"), card);
  help->setWordWrap(true);
  words->addWidget(help);
  count_ = new QLabel(card);
  words->addWidget(count_);
  all->addWidget(card);

  list_ = new QListWidget(this);
  list_->setObjectName(QStringLiteral("library.folders"));
  list_->setAccessibleName(text("Folders.Title"));
  list_->setItemDelegate(new FolderRow(list_));
  list_->setSelectionMode(QAbstractItemView::NoSelection);
  list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list_->setFrameShape(QFrame::NoFrame);
  list_->setMouseTracking(true);
  list_->setStyleSheet(QStringLiteral("QListWidget { background-color: palette(window); border: none; padding: 0px; }"));
  all->addWidget(list_, 1);

  connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { flip(item); });
  auto* space = new QShortcut(QKeySequence(Qt::Key_Space), list_);
  space->setContext(Qt::WidgetShortcut);
  connect(space, &QShortcut::activated, this, [this] { flip(list_->currentItem()); });
  connect(every, &QPushButton::clicked, this, [this] { setOff({}); });
  connect(none, &QPushButton::clicked, this, [this] {
    std::set<std::string> off = off_; // names of folders that are not here now stay as they are
    for (int i = 0; i < list_->count(); ++i) {
      off.insert(list_->item(i)->data(kNameRole).toString().toStdString());
    }
    setOff(std::move(off));
  });
  connect(done, &QPushButton::clicked, this, [this] { hooks_.done(); });
}

void FolderTagsPanel::fill(const std::vector<core::LibraryBranch>& folders, std::set<std::string> off) {
  off_ = std::move(off);
  list_->clear();
  const auto add = [this](const core::LibraryBranch& branch, bool inner) {
    if (branch.kind != core::LibraryBranch::Kind::Named) {
      return; // presets without a folder have no name to give
    }
    const auto at = branch.key.find_last_of(":/"); // the key has the name in lower case, as the tag is
    auto* item = new QListWidgetItem(list_);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    item->setData(kNameRole, qs(branch.key.substr(at + 1)));
    item->setData(kInnerRole, inner);
    item->setData(kCountRole, QString::number(branch.count()));
    item->setData(Qt::AccessibleTextRole, item->data(kNameRole));
  };
  for (const auto& outer : folders) {
    add(outer, false);
    for (const auto& inner : outer.inside) {
      add(inner, true);
    }
  }
  refresh();
}

void FolderTagsPanel::refresh() {
  std::set<QString> names;
  std::set<QString> used;
  for (int i = 0; i < list_->count(); ++i) {
    auto* item = list_->item(i);
    const QString name = item->data(kNameRole).toString();
    const bool on = !off_.contains(name.toStdString());
    item->setData(Qt::CheckStateRole, on ? Qt::Checked : Qt::Unchecked);
    names.insert(name);
    if (on) {
      used.insert(name);
    }
  }
  count_->setText(hooks_.text("Folders.Count").arg(used.size()).arg(names.size()));
}

void FolderTagsPanel::setOff(std::set<std::string> off) {
  if (off != off_) {
    off_ = std::move(off);
    refresh();
    hooks_.changed(off_);
  }
}

void FolderTagsPanel::flip(QListWidgetItem* item) {
  if (item != nullptr) {
    toggle(item->data(kNameRole).toString().toStdString());
  }
}

bool FolderTagsPanel::toggle(const std::string& name) {
  bool there = false;
  for (int i = 0; i < list_->count() && !there; ++i) {
    there = list_->item(i)->data(kNameRole).toString().toStdString() == name;
  }
  if (there) {
    auto off = off_;
    if (off.erase(name) == 0) {
      off.insert(name);
    }
    setOff(std::move(off));
  }
  return there;
}

void FolderTagsPanel::takeFocus() {
  list_->setFocus(Qt::OtherFocusReason);
}

} // namespace milkdobs::obs
