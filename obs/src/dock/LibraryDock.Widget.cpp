// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/LibraryDock.Widget.h"

#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

#include "dock/DockWidgets.h"
#include "dock/LibraryDock.Folders.h"
#include "milkdobs/core/RackModel.h"

namespace milkdobs::obs {

namespace {

constexpr int kMessageMs = 6000;
constexpr int kGap = 6;

constexpr std::array kGroups{core::LibraryGroup::None,
                             core::LibraryGroup::Folder,
                             core::LibraryGroup::Author,
                             core::LibraryGroup::Tag,
                             core::LibraryGroup::Rating};

/// A groove around the buttons of one choice, as in the rack's header.
QHBoxLayout* groove(QHBoxLayout* in, QWidget* parent) {
  auto* box = new Card(parent, Card::Fill::Groove);
  auto* layout = new QHBoxLayout(box);
  layout->setContentsMargins(2, 2, 2, 2);
  layout->setSpacing(0);
  in->addWidget(box, 0, Qt::AlignVCenter);
  return layout;
}

} // namespace

/// The search box, with how many presets it found inside.
class SearchBox final : public QLineEdit {
public:
  SearchBox(QWidget* parent, const QString& clearText) : QLineEdit(parent), clear_(new QPushButton(this)) {
    clear_->setObjectName(QStringLiteral("library.search.clear"));
    clear_->setText(QStringLiteral("\u00D7"));
    clear_->setAccessibleName(clearText);
    clear_->setToolTip(clearText);
    clear_->setCursor(Qt::ArrowCursor);
    clear_->setFocusPolicy(Qt::NoFocus); // Esc does it from the keyboard
    setLook(clear_, {.height = kMinTarget, .width = kMinTarget, .flat = true});
    clear_->hide();
    connect(clear_, &QPushButton::clicked, this, [this] { clear(); });
    connect(this, &QLineEdit::textChanged, this, [this] { arrange(); });
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, this, [this] { clear(); });
  }
  void setCount(const QString& count) {
    if (count != count_) {
      count_ = count;
      setAccessibleDescription(count);
      arrange();
    }
  }
  [[nodiscard]] const QString& count() const noexcept { return count_; }

protected:
  void resizeEvent(QResizeEvent* event) override {
    QLineEdit::resizeEvent(event);
    arrange();
  }
  void paintEvent(QPaintEvent* event) override {
    QLineEdit::paintEvent(event);
    QPainter painter(this);
    const QColor quiet = mix(palette().color(QPalette::Base), palette().color(QPalette::Text), 0.72);
    drawGlyph(&painter, Glyph::Search, QRectF(9, (height() - 14) / 2.0, 14, 14), quiet);
    painter.setPen(quiet);
    painter.drawText(rect().adjusted(0, 0, -right(), 0), Qt::AlignRight | Qt::AlignVCenter, count_);
  }

private:
  [[nodiscard]] int right() const { return text().isEmpty() ? 9 : kMinTarget + 6; }
  void arrange() {
    clear_->setVisible(!text().isEmpty());
    clear_->setGeometry(width() - kMinTarget - 2, (height() - kMinTarget) / 2, kMinTarget, kMinTarget);
    setTextMargins(24, 0, right() + fontMetrics().horizontalAdvance(count_) + 6, 0);
    update();
  }

  QPushButton* clear_;
  QString count_;
};

LibraryWidget::LibraryWidget(Hooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)), messageOver_(new QTimer(this)) {
  setObjectName(QStringLiteral("milkdobs.library"));
  list_ = std::make_unique<LibraryList>(hooks_.text);
  messageOver_->setSingleShot(true);
  messageOver_->setInterval(kMessageMs);
  connect(messageOver_, &QTimer::timeout, this, [this] { updateStatus(); });

  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(4, 4, 4, 4);
  all->setSpacing(kGap);
  auto* logo = new LogoBanner(this);
  logo->setObjectName(QStringLiteral("library.logo"));
  logo->setAccessibleName(hooks_.text("Logo"));
  all->addWidget(logo);
  all->addWidget(buildHeader());
  auto* list = new QVBoxLayout;
  list->setSpacing(0);
  headings_ = new LibraryHeadings(this, hooks_.text, [this] { requery(); });
  list->addWidget(headings_);
  tree_ = new LibraryTree(this,
                          list_.get(),
                          hooks_.text,
                          {.choose = [this](const std::string&) { updateEditor(); },
                           .heart = [this](const std::string& preset) { toggleFavourite(list_->rowOf(preset)); },
                           .cue = [this] { cueCurrent(); },
                           .opened = [this] { updateGroups(); },
                           .resized = [this] { alignHeadings(); }});
  tree_->setObjectName(QStringLiteral("library.list"));
  tree_->setAccessibleName(hooks_.text("List"));
  list->addWidget(tree_, 1);
  all->addLayout(list, 1);
  folders_ = new FolderTagsPanel(this,
                                 {.text = hooks_.text,
                                  .changed = [this](std::set<std::string> off) { setFoldersOff(std::move(off)); },
                                  .done = [this] { showFolders(false); }});
  folders_->hide();
  all->addWidget(folders_, 1);
  all->addWidget(buildFooter());

  fillTags();
  updateGroups();
  updateEditor();
  updateStatus();
}

LibraryWidget::~LibraryWidget() {
  tree_->setModel(nullptr); // list_ goes before the children do
}

QWidget* LibraryWidget::buildHeader() {
  const auto& text = hooks_.text;
  auto* card = new Card(this, Card::Fill::Open);
  auto* lines = new QVBoxLayout(card);
  lines->setContentsMargins(10, 8, 8, 8);
  lines->setSpacing(8);

  auto* head = new QHBoxLayout;
  head->setSpacing(6);
  auto* title = new QLabel(text("Heading"), card);
  title->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: bold;"));
  head->addWidget(title, 1);
  auto* reach = groove(head, card);
  reachButtons_ = new QButtonGroup(this);
  for (const auto& [id, name, key, help] :
       {std::tuple{0, "library.reach.selected", "Reach.selected", "Reach.selected.Help"},
        std::tuple{1, "library.reach.cursor", "Reach.cursor", "Reach.cursor.Help"}}) {
    auto* button = makeButton(card, QString::fromLatin1(name), text(key), text(key), true);
    button->setToolTip(text(help));
    setLook(button, {.height = kMinTarget, .flat = true, .pad = 7});
    setBadge(button, 0);
    reachButtons_->addButton(button, id);
    reach->addWidget(button);
  }
  reachButtons_->button(0)->setChecked(true);
  connect(reachButtons_, &QButtonGroup::idClicked, this, [this] {
    messageOver_->stop();
    updateStatus();
  });
  auto* ends = new QHBoxLayout;
  ends->setSpacing(0);
  auto* more = makeMenuButton(card, QStringLiteral("library.more"), text("Menu"));
  auto* menu = new QMenu(more);
  menu->setToolTipsVisible(true);
  floating_ = menu->addAction(text("Floating"));
  floating_->setObjectName(QStringLiteral("library.menu.floating"));
  floating_->setCheckable(true);
  floating_->setToolTip(text("Floating.Help"));
  connect(floating_, &QAction::triggered, this, [this](bool on) { hooks_.setFloating(on); });
  more->setMenu(menu);
  ends->addWidget(more);
  close_ = makeCloseButton(card, QStringLiteral("library.close"), text("Close"));
  close_->setToolTip(text("Close.Help"));
  close_->hide();
  connect(close_, &QPushButton::clicked, this, [this] { hooks_.close(); });
  ends->addWidget(close_);
  head->addLayout(ends);
  lines->addLayout(head);
  status_ = new ElidedLabel(card);
  status_->setObjectName(QStringLiteral("library.status"));
  lines->addWidget(status_);

  search_ = new SearchBox(card, text("Search.clear"));
  search_->setObjectName(QStringLiteral("library.search"));
  search_->setPlaceholderText(text("Search"));
  search_->setAccessibleName(text("Search"));
  search_->setFixedHeight(kButtonHeight);
  search_->setCount(text("Scanning"));
  lines->addWidget(search_);

  auto* filters = new QHBoxLayout;
  filters->setSpacing(6);
  const auto combo = [&](QComboBox* box, const char* name, const char* key) {
    nameControl(box, QString::fromLatin1(name), text(key));
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(4);
    box->setMaxVisibleItems(20);
    filters->addWidget(box, 1);
    return box;
  };
  which_ = combo(new QComboBox(card), "library.tab", "Tabs");
  for (const char* key :
       {"Tab.all", "Tab.favourites", "Tab.rated", "Tab.recent", "Tab.originals"}) { // LibraryTab's order
    which_->addItem(text(key));
  }
  tag_ = new PickBox(card);
  combo(tag_, "library.tags", "Tags");
  tag_->setFocusPolicy(Qt::StrongFocus); // for typing
  tag_->setToolTip(text("Tags.Help"));
  clear_ = makeButton(card, QStringLiteral("library.filters.clear"), text("Filters.clear"), text("Filters.clear.Help"));
  setLook(clear_, {.height = kMinTarget + 2, .flat = true, .pad = 8});
  clear_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  filters->addWidget(clear_);
  lines->addLayout(filters);

  auto* grouping = grouping_ = new QHBoxLayout;
  grouping->setSpacing(6);
  groupBy_ = new QLabel(text("GroupBy"), card);
  grouping->addWidget(groupBy_);
  auto* choice = groove(grouping, card);
  groups_ = new QButtonGroup(this);
  for (const auto group : kGroups) {
    const std::string name(core::libraryGroupName(group));
    const QString label = text(("GroupBy." + name).c_str());
    auto* button = makeButton(card,
                              QStringLiteral("library.group.") + qs(name),
                              label,
                              text("GroupBy") + QLatin1Char(' ') + label,
                              true);
    setLook(button, {.height = kMinTarget, .flat = true, .pad = 9});
    groups_->addButton(button, static_cast<int>(group));
    choice->addWidget(button);
  }
  grouping->addStretch(1);
  foldersButton_ =
      makeButton(card, QStringLiteral("library.folders.show"), {}, text("Folders.Title"), true);
  foldersButton_->setToolTip(text("Folders.show.Help"));
  setGlyph(foldersButton_, Glyph::Folder);
  foldAll_ = makeButton(card, QStringLiteral("library.foldall"), {}, text("FoldAll.close"));
  for (auto* button : {foldersButton_, foldAll_}) {
    setLook(button, {.height = kButtonHeight, .width = kButtonHeight});
    grouping->addWidget(button);
  }
  QSizePolicy keepsPlace = foldAll_->sizePolicy();
  keepsPlace.setRetainSizeWhenHidden(true); // the buttons beside it must not jump
  foldAll_->setSizePolicy(keepsPlace);
  lines->addLayout(grouping);

  connect(search_, &QLineEdit::textChanged, this, [this] { requery(); });
  connect(which_, &QComboBox::currentIndexChanged, this, [this] { requery(); });
  connect(tag_, &QComboBox::currentIndexChanged, this, [this] { requery(); });
  connect(clear_, &QPushButton::clicked, this, [this] { setFilter({}); });
  connect(groups_, &QButtonGroup::idClicked, this, [this](int id) { setGroup(static_cast<core::LibraryGroup>(id)); });
  connect(foldersButton_, &QPushButton::clicked, this, [this](bool on) { showFolders(on); });
  connect(foldAll_, &QPushButton::clicked, this, [this] { tree_->openAll(!tree_->anyOpen()); });
  connect(search_, &QLineEdit::returnPressed, this, [this] {
    if (currentPreset().empty()) {
      selectRow(0);
    }
    cueCurrent();
  });
  return card;
}

QWidget* LibraryWidget::buildFooter() {
  const auto& text = hooks_.text;
  auto* card = new Card(this, Card::Fill::Open);
  auto* lines = new QVBoxLayout(card);
  lines->setContentsMargins(10, 8, 8, 8);
  lines->setSpacing(8);
  auto* words = new QVBoxLayout;
  words->setSpacing(2);
  name_ = new ElidedLabel(card);
  name_->setObjectName(QStringLiteral("library.name"));
  name_->setStyleSheet(QStringLiteral("font-weight: bold;"));
  words->addWidget(name_);
  auto* from = new QHBoxLayout;
  from->setSpacing(5);
  from->addWidget(new GlyphLabel(card, Glyph::Folder));
  from_ = new ElidedLabel(card);
  from_->setObjectName(QStringLiteral("library.from"));
  from->addWidget(from_, 1);
  words->addLayout(from);
  lines->addLayout(words);

  auto* editor = new QHBoxLayout;
  editor->setSpacing(6);
  heart_ = makeButton(card, QStringLiteral("library.favourite"), {}, text("Favourite"), true);
  heart_->setToolTip(text("Favourite.Help"));
  setGlyph(heart_, Glyph::Heart);
  setLook(heart_, {.height = kStageHeight, .width = kStageHeight, .plain = true});
  editor->addWidget(heart_);
  auto* rating = groove(editor, card);
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* star = makeButton(
        card, QStringLiteral("library.rate%1").arg(number), {}, text("Rate").arg(number), true);
    setGlyph(star, Glyph::Star);
    setLook(star, {.height = kButtonHeight, .width = kMinTarget, .plain = true, .flat = true});
    connect(star, &QPushButton::clicked, this, [this, number] {
      updateEditor(); // they show what is stored, not what was pressed
      rateCurrent(number);
    });
    rating->addWidget(star);
    stars_[i] = star;
  }
  tagEdit_ = new QLineEdit(card);
  tagEdit_->setObjectName(QStringLiteral("library.tagedit"));
  tagEdit_->setAccessibleName(text("TagEdit"));
  tagEdit_->setPlaceholderText(text("TagEdit"));
  tagEdit_->setToolTip(text("TagEdit.Help"));
  tagEdit_->setMinimumWidth(60);
  tagEdit_->setFixedHeight(kStageHeight);
  editor->addWidget(tagEdit_, 1);
  cue_ = makeButton(card, QStringLiteral("library.cue"), text("Cue"), text("Cue"));
  cue_->setToolTip(text("Cue.Help"));
  setLook(cue_, {.height = kStageHeight, .width = 72, .primary = true});
  editor->addWidget(cue_);
  lines->addLayout(editor);

  connect(heart_, &QPushButton::clicked, this, [this] {
    updateEditor(); // it shows what is stored, not what was pressed
    toggleFavourite(list_->rowOf(currentPreset()));
  });
  connect(cue_, &QPushButton::clicked, this, [this] { cueCurrent(); });
  connect(tagEdit_, &QLineEdit::editingFinished, this, [this] { commitTags(); }); // Enter, or leaving the box
  auto* undo = new QShortcut(QKeySequence(Qt::Key_Escape), tagEdit_);
  undo->setContext(Qt::WidgetShortcut);
  connect(undo, &QShortcut::activated, this, [this] {
    tagEdit_->setModified(false);
    updateEditor();
  });
  return card;
}

void LibraryWidget::fillTags() {
  const QString chosen = tag_->currentData().toString();
  const std::vector<std::string> known =
      list_->library() != nullptr ? list_->library()->allTags() : std::vector<std::string>{};
  std::vector<std::pair<QString, QString>> items{{hooks_.text("Tags.any"), QString()}};
  for (const auto& tag : known) {
    items.emplace_back(qs(tag), qs(tag));
  }
  bool there = chosen.isEmpty() || std::binary_search(known.begin(), known.end(), chosen.toStdString());
  if (!there && chosen == askedTag_) {
    items.emplace_back(chosen, chosen);
    there = true;
  }
  const QSignalBlocker quiet(tag_); // whoever calls this runs the query
  refreshCombo(tag_, items, there ? chosen : QString());
  tag_->setEnabled(items.size() > 1);
}

void LibraryWidget::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  const int caption = groupBy_->isHidden() ? groupBy_->sizeHint().width() + grouping_->spacing() : 0;
  groupBy_->setHidden(grouping_->sizeHint().width() + caption > grouping_->parentWidget()->contentsRect().width() - 18);
}

/// The list loses the scroll bar's width to it, and the headings are not in the list.
void LibraryWidget::alignHeadings() {
  headings_->align(tree_->width() - tree_->viewport()->width());
  tree_->setColumns(headings_->columns());
}

void LibraryWidget::setFloats(bool on) {
  floating_->setChecked(on);
  close_->setVisible(on);
}

void LibraryWidget::setFilter(const core::PresetFilter& filter) {
  filling_ = true;
  search_->setText(qs(filter.text));
  which_->setCurrentIndex(static_cast<int>(filter.show));
  askedTag_ = qs(filter.tag);
  if (tag_->findData(askedTag_) < 0) {
    tag_->addItem(askedTag_, askedTag_);
    tag_->setEnabled(true);
  }
  tag_->setCurrentIndex(tag_->findData(askedTag_));
  tag_->settle();
  filling_ = false;
  showFolders(false);
  requery();
}

void LibraryWidget::requery() {
  if (filling_) {
    return;
  }
  core::LibraryQuery query;
  query.text = search_->text().toStdString();
  query.tab = static_cast<core::LibraryTab>(std::max(0, which_->currentIndex()));
  query.sort = headings_->sort();
  query.reversed = headings_->reversed();
  headings_->setFixedOrder(query.tab == core::LibraryTab::Recent);
  if (const QString tag = tag_->currentData().toString(); !tag.isEmpty()) {
    query.tags = core::PresetMetadata::parseTags(tag.toStdString()); // a source's filter can have several
  }
  clear_->setEnabled(!search_->text().trimmed().isEmpty() || query.tab != core::LibraryTab::All || !query.tags.empty());
  if (list_->requery(query, view_.group)) {
    tree_->showAgain(!search_->text().trimmed().isEmpty());
    tree_->restoreCurrent();
  }
  tree_->viewport()->update();
  updateCount();
  updateEditor();
}

void LibraryWidget::setGroup(core::LibraryGroup group) {
  showFolders(false);
  if (group == view_.group) {
    return;
  }
  view_.group = group;
  hooks_.keep(view_);
  updateGroups();
  requery();
}

void LibraryWidget::updateGroups() {
  if (folders_ == nullptr) {
    return; // still being built
  }
  groups_->button(static_cast<int>(view_.group))->setChecked(true);
  const bool panel = !folders_->isHidden();
  foldersButton_->setChecked(panel);
  const bool open = tree_->anyOpen();
  foldAll_->setVisible(!panel && view_.group != core::LibraryGroup::None);
  if (foldAll_->property("milkdobsOpen") != QVariant(open)) {
    foldAll_->setProperty("milkdobsOpen", open);
    setGlyph(foldAll_, open ? Glyph::CloseAll : Glyph::OpenAll);
    const QString words = hooks_.text(open ? "FoldAll.close" : "FoldAll.open");
    foldAll_->setAccessibleName(words);
    foldAll_->setToolTip(words);
  }
}

void LibraryWidget::showFolders(bool on) {
  if (on && folders_->isHidden() && list_->library() != nullptr) {
    folders_->fill(list_->library()->folders(), view_.foldersOff);
  }
  const bool hadFocus = folders_->isAncestorOf(focusWidget());
  folders_->setVisible(on);
  tree_->setVisible(!on);
  headings_->setVisible(!on);
  if (on) {
    folders_->takeFocus();
  } else if (hadFocus) {
    tree_->setFocus(Qt::OtherFocusReason);
  }
  updateGroups();
}

bool LibraryWidget::toggleFolder(const std::string& name) {
  if (folders_->isHidden() && list_->library() != nullptr) {
    folders_->fill(list_->library()->folders(), view_.foldersOff);
  }
  return folders_->toggle(name);
}

void LibraryWidget::setFoldersOff(std::set<std::string> off) {
  view_.foldersOff = std::move(off);
  hooks_.keep(view_);
  if (core::LibraryModel* library = list_->library()) {
    library->setFoldersOff(view_.foldersOff);
  }
  fillTags();
  requery();
}

void LibraryWidget::updateEditor() {
  if (cue_ == nullptr) {
    return; // still being built
  }
  const core::LibraryRow row = list_->rowAt(list_->rowOf(tree_->chosen()));
  const bool any = !row.id.empty();
  name_->setLine(any ? qs(row.name) : hooks_.text("NoPreset"));
  QStringList folders;
  for (const auto& tag : row.folderTags) {
    folders += qs(tag);
  }
  from_->setLine(folders.isEmpty() ? hooks_.text(any ? "FromFolders.none" : "NoPreset.Help")
                                   : hooks_.text("FromFolders").arg(folders.join(QStringLiteral(", "))));
  heart_->setEnabled(any);
  heart_->setChecked(row.info.favourite);
  cue_->setEnabled(any);
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    stars_[i]->setEnabled(any);
    stars_[i]->setChecked(static_cast<int>(i) < row.info.rating);
  }
  if (tagEdit_->isModified()) {
    return; // being typed: a preset that goes live or a new scan must not take the words away
  }
  tagged_ = row.id;
  tagsBefore_ = row.info.tags;
  tagEdit_->setEnabled(any);
  if (const QString tags = qs(core::PresetMetadata::joinTags(row.info.tags)); tagEdit_->text() != tags) {
    tagEdit_->setText(tags); // also clears isModified()
  }
}

bool LibraryWidget::toggleFavourite(int row) {
  const std::string preset = list_->presetAt(row);
  const bool on = !list_->rowAt(row).info.favourite;
  const auto command = core::libraryFavourite(preset, on);
  if (!command || !hooks_.edit(*command)) {
    return false;
  }
  setMessage(hooks_.text(on ? "Favourite.added" : "Favourite.removed").arg(qs(core::presetTitle(preset))));
  return true;
}

bool LibraryWidget::rateCurrent(int stars) {
  const std::string preset = currentPreset();
  const int rating = list_->rowAt(list_->rowOf(preset)).info.rating == stars ? 0 : stars;
  const auto command = core::libraryRate(preset, rating);
  if (!command || !hooks_.edit(*command)) {
    return false;
  }
  setMessage(rating == 0 ? hooks_.text("Rate.cleared").arg(qs(core::presetTitle(preset)))
                         : hooks_.text("Rate.set").arg(rating).arg(qs(core::presetTitle(preset))));
  return true;
}

bool LibraryWidget::commitTags() {
  if (!tagEdit_->isModified()) {
    return false;
  }
  const std::string preset = tagged_;
  const auto commands = core::libraryTags(preset, tagsBefore_, tagEdit_->text().toStdString());
  tagEdit_->setModified(false);
  bool sent = !commands.empty();
  for (const auto& command : commands) {
    sent = hooks_.edit(command) && sent;
  }
  if (sent) {
    setMessage(hooks_.text("TagEdit.saved").arg(qs(core::presetTitle(preset))));
  } else {
    updateEditor(); // nothing to store: back to what is there
  }
  return sent;
}

void LibraryWidget::updateCount() {
  if (const core::LibraryModel* library = list_->library()) {
    const auto all = library->size();
    const bool every = static_cast<std::size_t>(list_->rows()) == all;
    search_->setCount(every ? hooks_.text(all == 1 ? "Count.one" : "Count.all").arg(all)
                            : hooks_.text("Count").arg(list_->rows()).arg(all));
  }
}

void LibraryWidget::apply(LibraryChanges changes) {
  if (changes.view) {
    view_ = std::move(*changes.view); // once, before the first scan is in
    updateGroups();
  }
  if (!changes.model && changes.updates.empty()) {
    return;
  }
  const int scroll = tree_->verticalScrollBar()->value();
  bool tags = false;
  if (changes.model) {
    changes.model->setFoldersOff(view_.foldersOff); // they may have changed while it was scanning
    list_->setLibrary(std::move(changes.model));
    tags = true;
  }
  core::LibraryModel* library = list_->library();
  if (library == nullptr) {
    return; // nothing scanned yet: the scan will carry these
  }
  const bool scanned = tags;
  for (auto& update : changes.updates) {
    switch (update.kind) {
      case LibraryUpdate::Kind::Played:
        library->notePlayed(update.id);
        break;
      case LibraryUpdate::Kind::Prepared:
        library->setPrepareTime(update.id, update.ms);
        break;
      case LibraryUpdate::Kind::Metadata:
        library->setMetadata(std::move(update.metadata));
        tags = true;
        break;
    }
  }
  if (tags) {
    fillTags();
  }
  if (scanned && !folders_->isHidden()) {
    folders_->fill(library->folders(), view_.foldersOff);
  }
  requery();
  tree_->doItemsLayout(); // or the place to scroll back to is not there yet
  tree_->verticalScrollBar()->setValue(scroll);
}

void LibraryWidget::setPlaying(LibraryPlaying playing) {
  if (list_->setPlaying(std::move(playing))) {
    tree_->viewport()->update();
  }
}

void LibraryWidget::setReach(LibraryReach reach) {
  if (reach != reach_) {
    reach_ = std::move(reach);
    for (const auto& [id, count] : {std::pair{0, reach_.selected}, std::pair{1, reach_.cursorName.isEmpty() ? 0 : 1}}) {
      setBadge(reachButtons_->button(id), count);
      reachButtons_->button(id)->setAccessibleDescription(hooks_.text(count == 1 ? "Rows.one" : "Rows").arg(count));
    }
    updateStatus();
  }
}

void LibraryWidget::updateStatus() {
  if (messageOver_->isActive()) {
    return;
  }
  const bool cursor = reachButtons_->checkedId() == 1;
  const QString& names = cursor ? reach_.cursorName : reach_.selectedNames;
  status_->setLine(names.isEmpty() ? hooks_.text(cursor ? "CuesTo.cursor" : "NoTarget")
                                   : hooks_.text("CuesTo").arg(names));
}

void LibraryWidget::setMessage(const QString& message) {
  status_->setLine(message);
  messageOver_->start();
}

void LibraryWidget::focusSearch() {
  search_->setFocus(Qt::ShortcutFocusReason);
  search_->selectAll();
}

bool LibraryWidget::cueCurrent() {
  const std::string preset = currentPreset();
  if (preset.empty()) {
    return false;
  }
  setMessage(hooks_.cue(preset, reachButtons_->checkedId() == 1));
  return true;
}

void LibraryWidget::selectRow(int row) {
  if (row >= 0 && row < list_->rows()) {
    tree_->selectRow(row);
  }
}

int LibraryWidget::rows() const {
  return list_->rows();
}
std::string LibraryWidget::presetAt(int row) const {
  return list_->presetAt(row);
}
std::string LibraryWidget::currentPreset() const {
  return list_->rowOf(tree_->chosen()) >= 0 ? tree_->chosen() : std::string{};
}
const core::LibraryModel* LibraryWidget::library() const noexcept {
  return list_->library();
}

} // namespace milkdobs::obs
