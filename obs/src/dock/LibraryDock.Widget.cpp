// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/LibraryDock.Widget.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QRadioButton>
#include <QScrollBar>
#include <QShortcut>
#include <QTabBar>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>
#include <vector>

#include "milkdobs/core/RackModel.h"

namespace milkdobs::obs {

namespace {

enum Column : int { Favourite, Rating, Name, Tags, Prepare, Columns };

QString qs(const std::string& text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

/// The query's result over the core model. Only the rows on screen are ever made into text.
class LibraryList final : public QAbstractTableModel {
public:
  explicit LibraryList(std::function<QString(const char*)> text) : text_(std::move(text)) {}

  [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override {
    return parent.isValid() ? 0 : static_cast<int>(shown_.size());
  }
  [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override {
    return parent.isValid() ? 0 : Columns;
  }

  [[nodiscard]] QVariant
  headerData(int section, Qt::Orientation orientation, int role) const override {
    static constexpr const char* kKeys[] = {
        "Column.favourite", "Column.rating", "Column.name", "Column.tags", "Column.prepare"};
    if (orientation != Qt::Horizontal || section < 0 || section >= Columns) {
      return {};
    }
    if (section == Favourite && role == Qt::DisplayRole) {
      return QStringLiteral("\u2665"); // the column is as narrow as its heart
    }
    if (role != Qt::DisplayRole &&
        (section != Favourite || (role != Qt::AccessibleTextRole && role != Qt::ToolTipRole))) {
      return {};
    }
    return text_(kKeys[section]);
  }

  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid() || index.row() >= rowCount() ||
        (role != Qt::DisplayRole && role != Qt::ToolTipRole && role != Qt::AccessibleTextRole)) {
      return {};
    }
    const core::LibraryRow row = library_->row(shown_[static_cast<std::size_t>(index.row())]);
    if (role == Qt::ToolTipRole && index.column() == Favourite) {
      return text_(row.info.favourite ? "Favourite.remove" : "Favourite.add");
    }
    if (role == Qt::ToolTipRole) {
      return qs(row.folder.empty() ? row.name : row.folder + "/" + row.name);
    }
    switch (index.column()) {
      case Favourite:
        if (role == Qt::AccessibleTextRole) {
          return text_(row.info.favourite ? "Favourite.yes" : "Favourite.no");
        }
        return row.info.favourite ? QStringLiteral("\u2665") : QStringLiteral("\u2661");
      case Rating:
        if (role == Qt::AccessibleTextRole) {
          return row.info.rating;
        }
        return QString(row.info.rating, QChar(0x2605));
      case Name:
        return qs(row.name);
      case Tags:
        return qs(core::PresetMetadata::joinTags(row.info.tags));
      case Prepare:
        return row.lastPrepareMs
                   ? QStringLiteral("%1 ms").arg(static_cast<int>(*row.lastPrepareMs + 0.5F))
                   : QString();
      default:
        return {};
    }
  }

  [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override {
    return index.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled
                           : Qt::NoItemFlags;
  }
  [[nodiscard]] QStringList mimeTypes() const override {
    return {QString::fromLatin1(kPresetMimeType)};
  }
  [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override {
    if (indexes.isEmpty()) {
      return nullptr;
    }
    auto* data = new QMimeData;
    data->setData(QString::fromLatin1(kPresetMimeType),
                  QByteArray::fromStdString(presetAt(indexes.front().row())));
    return data;
  }
  [[nodiscard]] Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }

  [[nodiscard]] std::string presetAt(int row) const {
    return row >= 0 && row < rowCount() ? library_->row(shown_[static_cast<std::size_t>(row)]).id
                                        : std::string{};
  }
  [[nodiscard]] core::PresetInfo infoAt(int row) const {
    return row >= 0 && row < rowCount() ? library_->row(shown_[static_cast<std::size_t>(row)]).info
                                        : core::PresetInfo{};
  }
  [[nodiscard]] int rowOf(const std::string& preset) const {
    for (int row = 0; !preset.empty() && row < rowCount(); ++row) {
      if (presetAt(row) == preset) {
        return row;
      }
    }
    return -1;
  }

  [[nodiscard]] core::LibraryModel* library() const noexcept { return library_.get(); }

  /// Swaps in a new scan and its result.
  void reset(std::unique_ptr<core::LibraryModel> library, const core::LibraryQuery& query) {
    beginResetModel();
    library_ = std::move(library);
    shown_ = library_ ? library_->query(query) : std::vector<std::size_t>{};
    endResetModel();
  }
  /// Runs the query again. True when the rows changed; otherwise only their contents may have.
  bool requery(const core::LibraryQuery& query) {
    if (!library_) {
      return false;
    }
    auto shown = library_->query(query);
    if (shown == shown_) {
      if (!shown_.empty()) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, Columns - 1));
      }
      return false;
    }
    beginResetModel();
    shown_ = std::move(shown);
    endResetModel();
    return true;
  }

private:
  std::function<QString(const char*)> text_;
  std::unique_ptr<core::LibraryModel> library_;
  std::vector<std::size_t> shown_;
};

LibraryWidget::LibraryWidget(Hooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)) {
  setObjectName(QStringLiteral("milkdobs.library"));
  const auto& text = hooks_.text;
  list_ = std::make_unique<LibraryList>(text);

  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(4, 4, 4, 4);
  all->setSpacing(4);

  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("library.search"));
  search_->setPlaceholderText(text("Search"));
  search_->setAccessibleName(text("Search"));
  search_->setClearButtonEnabled(true);
  all->addWidget(search_);

  auto* filter = new QHBoxLayout;
  tabs_ = new QTabBar(this);
  tabs_->setObjectName(QStringLiteral("library.tab"));
  tabs_->setAccessibleName(text("Tabs"));
  tabs_->setExpanding(false);
  for (const char* key : {"Tab.all",
                          "Tab.favourites",
                          "Tab.rated",
                          "Tab.recent",
                          "Tab.originals"}) { // LibraryTab's order
    tabs_->addTab(text(key));
  }
  tags_ = new QToolButton(this);
  tags_->setObjectName(QStringLiteral("library.tags"));
  tags_->setAccessibleName(text("Tags"));
  tags_->setText(text("Tags"));
  tags_->setPopupMode(QToolButton::InstantPopup);
  tags_->setMenu(new QMenu(tags_));
  tags_->setMinimumHeight(28);
  filter->addWidget(tabs_, 1);
  filter->addWidget(tags_);
  all->addLayout(filter);

  auto* line = new QHBoxLayout;
  line->addWidget(new QLabel(text("CueTo"), this));
  reach_ = new QButtonGroup(this);
  auto* selected = new QRadioButton(text("CueTo.selected"), this);
  selected->setObjectName(QStringLiteral("library.reach.selected"));
  auto* cursor = new QRadioButton(text("CueTo.cursor"), this);
  cursor->setObjectName(QStringLiteral("library.reach.cursor"));
  selected->setChecked(true);
  reach_->addButton(selected, 0);
  reach_->addButton(cursor, 1);
  line->addWidget(selected);
  line->addWidget(cursor);
  line->addStretch(1);
  line->addWidget(new QLabel(text("Sort"), this));
  sort_ = new QComboBox(this);
  sort_->setObjectName(QStringLiteral("library.sort"));
  sort_->setAccessibleName(text("Sort"));
  sort_->setMinimumHeight(28);
  for (const auto sort :
       {core::LibrarySort::Name, core::LibrarySort::Rating, core::LibrarySort::PrepareTime}) {
    const std::string name(core::librarySortName(sort));
    sort_->addItem(text(("Sort." + name).c_str()), qs(name));
  }
  line->addWidget(sort_);
  all->addLayout(line);

  view_ = new QTreeView(this);
  view_->setObjectName(QStringLiteral("library.list"));
  view_->setAccessibleName(text("List"));
  view_->setModel(list_.get());
  view_->setRootIsDecorated(false);
  view_->setUniformRowHeights(true); // the view then never measures 10 000 rows
  view_->setAllColumnsShowFocus(true);
  view_->setSelectionBehavior(QAbstractItemView::SelectRows);
  view_->setSelectionMode(QAbstractItemView::SingleSelection);
  view_->setDragEnabled(true);
  view_->setDragDropMode(QAbstractItemView::DragOnly);
  view_->setToolTip(text("DragHelp"));
  auto* header = view_->header();
  header->setStretchLastSection(false);
  header->setSectionResizeMode(
      Name, QHeaderView::Stretch); // fixed widths elsewhere: no measuring of every row
  header->setMinimumSectionSize(20);
  header->setSectionResizeMode(Favourite, QHeaderView::Fixed);
  view_->setColumnWidth(Favourite, 28);
  view_->setColumnWidth(Rating, 80);
  view_->setColumnWidth(Tags, 140);
  view_->setColumnWidth(Prepare, 70);
  all->addWidget(view_, 1);

  auto* editor = new QHBoxLayout; // for the chosen preset
  message_ = new QLabel(this);
  message_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  count_ = new QLabel(text("Scanning"), this);
  heart_ = new QToolButton(this);
  heart_->setObjectName(QStringLiteral("library.favourite"));
  heart_->setCheckable(true);
  heart_->setMinimumHeight(28);
  heart_->setText(text("Favourite"));
  heart_->setToolTip(text("Favourite.Help"));
  editor->addWidget(heart_);
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* star = new QToolButton(this);
    star->setObjectName(QStringLiteral("library.rate%1").arg(number));
    star->setCheckable(true);
    star->setMinimumHeight(28);
    star->setAccessibleName(text("Rate").arg(number));
    star->setToolTip(text("Rate").arg(number));
    connect(star, &QToolButton::clicked, this, [this, number] {
      updateEditor(); // they show what is stored, not what was pressed
      rateCurrent(number);
    });
    editor->addWidget(star);
    stars_[i] = star;
  }
  tagEdit_ = new QLineEdit(this);
  tagEdit_->setObjectName(QStringLiteral("library.tagedit"));
  tagEdit_->setAccessibleName(text("TagEdit"));
  tagEdit_->setPlaceholderText(text("TagEdit"));
  tagEdit_->setToolTip(text("TagEdit.Help"));
  tagEdit_->setMinimumWidth(80);
  editor->addWidget(tagEdit_, 1);
  all->addLayout(editor);

  auto* foot = new QHBoxLayout;
  foot->addWidget(message_, 1);
  foot->addWidget(count_);
  all->addLayout(foot);

  connect(search_, &QLineEdit::textChanged, this, [this] { requery(false); });
  connect(tabs_, &QTabBar::currentChanged, this, [this] { requery(false); });
  connect(sort_, &QComboBox::currentIndexChanged, this, [this] { requery(false); });
  connect(view_, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
    if (index.column() != Favourite) { // two quick clicks on a heart must not cue
      cueCurrent();
    }
  });
  connect(view_, &QTreeView::clicked, this, [this](const QModelIndex& index) {
    if (index.column() == Favourite) {
      toggleFavourite(index.row());
    }
  });
  connect(heart_, &QToolButton::clicked, this, [this] {
    updateEditor(); // it shows what is stored, not what was pressed
    toggleFavourite(view_->currentIndex().row());
  });
  connect(tagEdit_, &QLineEdit::editingFinished, this, [this] { commitTags(); }); // Enter, or leaving the box
  auto* undo = new QShortcut(QKeySequence(Qt::Key_Escape), tagEdit_);
  undo->setContext(Qt::WidgetShortcut);
  connect(undo, &QShortcut::activated, this, [this] {
    tagEdit_->setModified(false);
    updateEditor();
  });
  connect(view_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { updateEditor(); });
  for (const int key : {Qt::Key_Return, Qt::Key_Enter}) {
    auto* shortcut = new QShortcut(QKeySequence(key), view_);
    shortcut->setContext(Qt::WidgetShortcut);
    connect(shortcut, &QShortcut::activated, this, [this] { cueCurrent(); });
  }
  connect(search_, &QLineEdit::returnPressed, this, [this] {
    if (currentPreset().empty()) {
      selectRow(0);
    }
    cueCurrent();
  });
  buildTagMenu();
  updateEditor();
}

LibraryWidget::~LibraryWidget() {
  view_->setModel(nullptr); // list_ goes before the children do
}

void LibraryWidget::buildTagMenu() {
  QMenu* menu = tags_->menu();
  menu->clear();
  std::vector<std::string> known =
      list_->library() != nullptr ? list_->library()->allTags() : std::vector<std::string>{};
  std::erase_if(tagFilter_, [&](const std::string& tag) {
    return std::find(known.begin(), known.end(), tag) == known.end();
  });
  for (const auto& tag : known) {
    QAction* action = menu->addAction(qs(tag));
    action->setCheckable(true);
    action->setChecked(std::find(tagFilter_.begin(), tagFilter_.end(), tag) != tagFilter_.end());
    connect(action, &QAction::toggled, this, [this, tag](bool on) {
      std::erase(tagFilter_, tag);
      if (on) {
        tagFilter_.push_back(tag);
      }
      requery(false);
    });
  }
  tags_->setEnabled(!known.empty());
  tags_->setText(tagFilter_.empty()
                     ? hooks_.text("Tags")
                     : hooks_.text("Tags") + QStringLiteral(" (%1)").arg(tagFilter_.size()));
}

void LibraryWidget::requery(bool newModel) {
  core::LibraryQuery query;
  query.text = search_->text().toStdString();
  query.tab = static_cast<core::LibraryTab>(std::max(0, tabs_->currentIndex()));
  query.sort = core::parseLibrarySort(sort_->currentData().toString().toStdString())
                   .value_or(core::LibrarySort::Name);
  query.tags = tagFilter_;
  tags_->setText(tagFilter_.empty()
                     ? hooks_.text("Tags")
                     : hooks_.text("Tags") + QStringLiteral(" (%1)").arg(tagFilter_.size()));
  const std::string current = newModel ? std::string{} : currentPreset();
  if (list_->requery(query) && !current.empty()) {
    selectRow(list_->rowOf(current));
  }
  updateCount();
  updateEditor();
}

void LibraryWidget::updateEditor() {
  const QModelIndex current = view_->currentIndex();
  const core::PresetInfo info = list_->infoAt(current.row());
  heart_->setEnabled(current.isValid());
  heart_->setChecked(info.favourite);
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const bool lit = static_cast<int>(i) < info.rating;
    stars_[i]->setEnabled(current.isValid());
    stars_[i]->setChecked(lit);
    stars_[i]->setText(lit ? QStringLiteral("\u2605") : QStringLiteral("\u2606"));
  }
  if (tagEdit_->isModified()) {
    return; // being typed: a preset that goes live or a new scan must not take the words away
  }
  tagged_ = currentPreset();
  tagsBefore_ = info.tags;
  tagEdit_->setEnabled(current.isValid());
  if (const QString tags = qs(core::PresetMetadata::joinTags(info.tags)); tagEdit_->text() != tags) {
    tagEdit_->setText(tags); // also clears isModified()
  }
}

bool LibraryWidget::toggleFavourite(int row) {
  const std::string preset = list_->presetAt(row);
  const bool on = !list_->infoAt(row).favourite;
  const auto command = core::libraryFavourite(preset, on);
  if (!command || !hooks_.edit(*command)) {
    return false;
  }
  setMessage(hooks_.text(on ? "Favourite.added" : "Favourite.removed").arg(qs(core::presetTitle(preset))));
  return true;
}

bool LibraryWidget::rateCurrent(int stars) {
  const std::string preset = currentPreset();
  const int rating = list_->infoAt(view_->currentIndex().row()).rating == stars ? 0 : stars;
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
    count_->setText(hooks_.text("Count").arg(list_->rowCount()).arg(library->size()));
  }
}

void LibraryWidget::apply(LibraryChanges changes) {
  if (!changes.model && changes.updates.empty()) {
    return;
  }
  const std::string current = currentPreset();
  const int scroll = view_->verticalScrollBar()->value();
  bool metadata = false;
  if (changes.model) {
    list_->reset(std::move(changes.model), {});
    metadata = true;
  }
  core::LibraryModel* library = list_->library();
  if (library == nullptr) {
    return; // nothing scanned yet: the scan will carry these
  }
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
        metadata = true;
        break;
    }
  }
  if (metadata) {
    buildTagMenu();
  }
  requery(true);
  selectRow(list_->rowOf(current));
  view_->verticalScrollBar()->setValue(scroll);
}

void LibraryWidget::setMessage(const QString& message) {
  message_->setText(message);
  message_->setToolTip(message);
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
  setMessage(hooks_.cue(preset, reach_->checkedId() == 1));
  return true;
}

void LibraryWidget::selectRow(int row) {
  if (row >= 0 && row < list_->rowCount()) {
    view_->setCurrentIndex(list_->index(row, Name));
  }
}

int LibraryWidget::rows() const {
  return list_->rowCount();
}
std::string LibraryWidget::presetAt(int row) const {
  return list_->presetAt(row);
}
std::string LibraryWidget::currentPreset() const {
  const QModelIndex index = view_->currentIndex();
  return index.isValid() ? list_->presetAt(index.row()) : std::string{};
}
const core::LibraryModel* LibraryWidget::library() const noexcept {
  return list_->library();
}

} // namespace milkdobs::obs
