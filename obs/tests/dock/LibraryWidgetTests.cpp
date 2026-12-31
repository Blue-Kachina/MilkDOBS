// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's look and behaviour (docs/06 "The library") without OBS and without a window on the desktop. The
// pictures go to dock-shots, for people to look at. LibraryDockTests.cpp times it with a full pack.

#include <QAbstractButton>
#include <QAction>
#include <QAbstractItemView>
#include <QAccessible>
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dock/DockWidgets.h"
#include "dock/LibraryDock.Widget.h"

using namespace milkdobs;
using core::LibraryGroup;
using obs::LibraryWidget;

namespace {

std::string idOf(const std::string& folder, const std::string& name) {
  return "D:/Cream/" + folder + "/" + name + ".milk";
}

struct Fixture {
  std::map<QString, QString> locale;
  std::set<std::string> missing;
  std::vector<std::pair<std::string, bool>> cued;
  std::vector<core::LibraryView> kept;
  std::vector<core::Command> edits;
  std::vector<bool> floated;
  int closed = 0;
  core::PresetMetadata metadata;
  QPalette before = QApplication::palette();
  LibraryWidget* widget = nullptr;

  Fixture() {
    QPalette dark; // near OBS's Yami
    dark.setColor(QPalette::Window, QColor(0x1d, 0x1f, 0x26));
    dark.setColor(QPalette::Base, QColor(0x27, 0x2a, 0x33));
    dark.setColor(QPalette::Button, QColor(0x3c, 0x40, 0x4d));
    dark.setColor(QPalette::Light, QColor(0x5b, 0x62, 0x73));
    dark.setColor(QPalette::Highlight, QColor(0x28, 0x4c, 0xb8));
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText}) {
      dark.setColor(role, QColor(0xfe, 0xfe, 0xfe));
    }
    dark.setColor(QPalette::PlaceholderText, QColor(0xa0, 0xa2, 0xa8));
    QApplication::setPalette(dark);
    QFile file(QStringLiteral(MILKDOBS_LOCALE_FILE));
    REQUIRE(file.open(QIODevice::ReadOnly));
    for (const QByteArray& raw : file.readAll().split('\n')) {
      const QString line = QString::fromUtf8(raw).trimmed();
      if (const auto at = line.indexOf(QStringLiteral("=\"")); at > 0) {
        locale[line.left(at)] = line.mid(at + 2, line.size() - at - 3);
      }
    }
    widget = new LibraryWidget({[this](const char* key) {
                                  const auto it = locale.find(QStringLiteral("MilkDOBS.Library.") + QString::fromUtf8(key));
                                  if (it == locale.end()) {
                                    missing.insert(key);
                                    return QString::fromUtf8(key);
                                  }
                                  return it->second;
                                },
                                [this](const std::string& preset, bool cursor) {
                                  cued.emplace_back(preset, cursor);
                                  return QStringLiteral("Cued to 1");
                                },
                                [this](const core::Command& command) {
                                  edits.push_back(command);
                                  return true;
                                },
                                [this](const core::LibraryView& view) { kept.push_back(view); },
                                [this](bool on) { floated.push_back(on); },
                                [this] { ++closed; }});
    widget->setAttribute(Qt::WA_DontShowOnScreen);
    widget->resize(420, 960);
    widget->show();
  }
  ~Fixture() {
    delete widget;
    QApplication::setPalette(before);
    CHECK(missing == std::set<std::string>{});
  }

  /// The presets of the user's own two sources, more or less.
  void fill() {
    const std::vector<std::pair<std::string, std::vector<std::string>>> pack{
        {"Particles/Blobby",
         {"$$$ Royal - Mashup (287)", "$$$ Royal - Mashup (372)", "amandio c - pole - mess", "amandio c - pulse",
          "bdrv + al EoS - more waveforms 5 mx", "geite' - bornless", "geite' - spooksville roams",
          "lice - veritubule", "Martin - QBikal - Surface Turbulence II hakanh mash-up k ripoff"}},
        {"Particles/Crystal", {"shifter - plasmic", "shifter - plasmic fact"}},
        {"Particles/Grid", {"EoS - matrix cube F dots", "271 nz+"}},
        {"Waveform/Wire Flower",
         {"Geiss - Drift", "Geiss - Flower", "Flexi - explosion", "cellular growth", "Zylot - Rays (Burst)"}}};
    std::vector<core::LibraryPreset> presets;
    for (const auto& [folder, names] : pack) {
      for (const auto& name : names) {
        presets.push_back({idOf(folder, name), false, "", folder});
      }
    }
    metadata.set("geite' - bornless.milk", {4, false, {"slow"}, true});
    metadata.set("Geiss - Drift.milk", {4, false, {}, true});
    metadata.set("amandio c - pulse.milk", {3, false, {}});
    obs::LibraryChanges changes;
    changes.view = core::LibraryView{};
    changes.model = std::make_unique<core::LibraryModel>();
    changes.model->setPresets(std::move(presets));
    changes.model->setMetadata(metadata);
    changes.model->setPrepareTime(idOf("Particles/Blobby", "geite' - bornless"), 64.0F);
    widget->apply(std::move(changes));
    widget->setReach({2, QStringLiteral("1 Background, 2 Overlay"), {}});
    widget->setPlaying({{{1, "amandio c - pulse"}, {2, "Geiss - Drift"}}, {{1, "geite' - bornless"}}});
  }
  template<typename T = QAbstractButton> T* find(const char* name) {
    auto* found = widget->findChild<T*>(QString::fromLatin1(name));
    INFO(name);
    REQUIRE(found != nullptr);
    return found;
  }
  obs::LibraryTree& tree() { return *dynamic_cast<obs::LibraryTree*>(find<QTreeView>("library.list")); }
  obs::LibraryList& list() { return *dynamic_cast<obs::LibraryList*>(tree().model()); }
  void choose(const std::string& preset) { widget->selectRow(list().rowOf(preset)); }
  void shot(const char* name) {
    QApplication::processEvents();
    CHECK(widget->grab().save(QStringLiteral(MILKDOBS_SHOT_DIR "/%1.png").arg(QString::fromLatin1(name))));
  }
  /// What can be seen, by indentation.
  QStringList seen() {
    QStringList out;
    for (QModelIndex i = list().index(0, 0); i.isValid(); i = tree().indexBelow(i)) {
      out += QString(list().depth(i) * 2, QLatin1Char(' ')) + i.data().toString();
    }
    return out;
  }
};

} // namespace

TEST_CASE("the library groups by folder first and every grouping has its picture", "[library][dock]") {
  Fixture f;
  f.shot("library-empty");
  f.fill();
  const std::string bornless = idOf("Particles/Blobby", "geite' - bornless");
  f.choose(bornless);
  CHECK(f.widget->view().group == LibraryGroup::Folder);
  CHECK(f.seen().mid(0, 3) == QStringList{"Particles", "  Blobby", "    $$$ Royal - Mashup (287)"});
  CHECK(f.find("library.group.folder")->isChecked());
  CHECK(f.find("library.favourite")->isChecked());
  CHECK(f.find<QLabel>("library.name")->text() == "geite' - bornless");
  CHECK(f.find<QLabel>("library.from")->text() == "From its folders: particles, blobby");
  CHECK(f.find<QLabel>("library.status")->text() == "Cues to: 1 Background, 2 Overlay");
  f.shot("library-folder");
  { // the groups are cards that stand out from what is behind them
    const QImage image = f.tree().grab().toImage();
    const QRect heading = f.tree().visualRect(f.list().index(0, 0));
    CHECK(image.pixelColor(heading.center().x(), 3) == QApplication::palette().color(QPalette::Base));
  }

  f.find("library.group.author")->click();
  CHECK(f.kept.back().group == LibraryGroup::Author);
  // Under the author's name the title is enough. Authors with one preset share a group.
  CHECK(f.seen().mid(0, 3) == QStringList{"$$$ Royal", "  Mashup (287)", "  Mashup (372)"});
  CHECK(f.seen().contains("Other authors"));
  CHECK(f.seen().contains("  EoS - matrix cube F dots"));
  CHECK(f.widget->currentPreset() == bornless); // it stays chosen
  f.shot("library-author");
  f.find("library.group.tag")->click();
  f.shot("library-tag");
  f.find("library.group.rating")->click();
  CHECK(f.seen().mid(0, 1) == QStringList{"4 stars"});
  f.shot("library-rating");
  f.find("library.group.none")->click();
  CHECK(f.seen().size() == f.widget->rows());
  CHECK_FALSE(f.find("library.foldall")->isVisible());
  f.shot("library-none");
  f.find("library.sort.prepare")->click();
  CHECK(f.widget->presetAt(0) == bornless);
  f.shot("library-speed");
  CHECK(f.kept.size() == 4); // what is sorted or searched is not kept
}

TEST_CASE("the headings over the list sort it, and are no filter", "[library][dock]") {
  Fixture f;
  f.fill();
  f.find("library.group.none")->click();
  auto* name = f.find("library.sort.name");
  auto* rating = f.find("library.sort.rating");
  auto* speed = f.find("library.sort.prepare");
  const std::string first = f.widget->presetAt(0);
  const std::string end = f.widget->presetAt(f.widget->rows() - 1);
  CHECK(name->isChecked());
  CHECK(name->accessibleDescription() == "A to Z");
  name->click(); // the one it is sorted by: the other way round
  CHECK(name->isChecked());
  CHECK(name->accessibleDescription() == "Z to A");
  CHECK(f.widget->presetAt(0) == end);
  rating->click();
  CHECK_FALSE(name->isChecked());
  CHECK(rating->isChecked());
  CHECK(rating->accessibleDescription() == "Most stars first");
  CHECK(rating->sizeHint().width() <= rating->width()); // bold and with its arrow, all of it can be read
  CHECK(f.widget->presetAt(0) == idOf("Waveform/Wire Flower", "Geiss - Drift"));
  f.shot("library-by-rating");
  rating->click();
  CHECK(f.widget->presetAt(0) == idOf("Particles/Blobby", "amandio c - pulse")); // 3 stars, not none
  CHECK_FALSE(f.find("library.filters.clear")->isEnabled());
  name->click(); // a new one starts the usual way round
  CHECK(f.widget->presetAt(0) == first);

  // The columns are where their headings are, with a scroll bar and without.
  const auto numbersEnd = [&] {
    const auto* view = f.tree().viewport();
    CHECK(speed->mapTo(f.widget, QPoint(speed->width(), 0)).x() == view->mapTo(f.widget, QPoint(view->width(), 0)).x() - 4);
    CHECK(rating->mapTo(f.widget, QPoint(rating->width(), 0)).x() == speed->mapTo(f.widget, QPoint()).x());
  };
  QApplication::processEvents();
  numbersEnd();
  const int wide = f.tree().viewport()->width();
  f.widget->resize(420, 600);
  QApplication::processEvents();
  CHECK(f.tree().viewport()->width() < wide);
  numbersEnd();

  f.find<QComboBox>("library.tab")->setCurrentIndex(static_cast<int>(core::LibraryTab::Recent)); // its own order
  CHECK_FALSE(name->isChecked());
  CHECK_FALSE(name->isEnabled());
  f.find<QComboBox>("library.tab")->setCurrentIndex(0);
  CHECK(name->isChecked());
  f.widget->showFolders(true);
  CHECK_FALSE(name->isVisible());
}

TEST_CASE("the library floats, docks and closes as the controller does", "[library][dock]") {
  Fixture f;
  CHECK(f.find<QWidget>("library.logo")->isVisible());
  auto* close = f.find("library.close");
  auto* floating = f.widget->findChild<QAction*>("library.menu.floating");
  REQUIRE(floating != nullptr);
  CHECK_FALSE(close->isVisible()); // docked
  floating->trigger();
  CHECK(f.floated == std::vector<bool>{true});
  f.widget->setFloats(true);
  CHECK(close->isVisible());
  CHECK(floating->isChecked());
  close->click();
  CHECK(f.closed == 1);
  f.fill();
  f.shot("library-floating");
  floating->trigger();
  CHECK(f.floated.back() == false);
}

TEST_CASE("groups close and open, and a search opens them only for its time", "[library][dock]") {
  Fixture f;
  f.fill();
  f.choose(idOf("Particles/Blobby", "geite' - bornless"));
  auto* fold = f.find("library.foldall");
  CHECK(fold->accessibleName() == "Close all groups");
  fold->click();
  CHECK(f.seen() == QStringList{"Particles", "  Blobby", "  Crystal", "  Grid", "Waveform", "  Wire Flower"});
  CHECK(fold->accessibleName() == "Open all groups");
  CHECK(f.widget->currentPreset() == idOf("Particles/Blobby", "geite' - bornless")); // out of sight, still chosen
  CHECK(f.widget->cueCurrent());
  CHECK(f.cued.size() == 1);
  // A closed group says what is inside.
  const QModelIndex blobby = f.list().index(0, 0, f.list().index(0, 0));
  CHECK(f.list().liveOn(blobby) == "1");
  CHECK(f.list().nextOn(blobby) == "1");
  CHECK(f.list().liveOn(f.list().index(1, 0)) == "2");
  f.shot("library-closed");

  auto* search = f.find<QLineEdit>("library.search");
  search->setText("wire");
  CHECK(f.widget->rows() == 5); // the folder's name is a tag
  CHECK(f.seen().size() == 7);
  f.shot("library-search");
  search->clear();
  CHECK(f.seen().size() == 6); // closed again

  // The keyboard: a heading opens with Enter, and choosing a row opens what it is under.
  f.tree().setCurrentIndex(f.list().index(1, 0, f.list().index(0, 0)));
  QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(&f.tree(), &enter);
  CHECK(f.seen().contains("    shifter - plasmic"));
  CHECK(f.cued.size() == 1);
  f.choose(idOf("Waveform/Wire Flower", "Geiss - Drift"));
  CHECK(f.seen().contains("    Geiss - Drift"));
  QKeyEvent again(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(&f.tree(), &again);
  REQUIRE(f.cued.size() == 2);
  CHECK(f.cued.back() == std::pair{idOf("Waveform/Wire Flower", "Geiss - Drift"), false});
  // What was opened by hand stays so after a rating changes.
  obs::LibraryChanges changes;
  obs::LibraryUpdate update;
  update.kind = obs::LibraryUpdate::Kind::Metadata;
  update.metadata = f.metadata;
  update.metadata.set("271 nz+.milk", {2, false, {}});
  changes.updates.push_back(std::move(update));
  const auto before = f.seen();
  f.widget->apply(std::move(changes));
  CHECK(f.seen() == before);
}

TEST_CASE("folder names are switched off as tags in their panel", "[library][dock]") {
  Fixture f;
  f.fill();
  f.choose(idOf("Particles/Blobby", "geite' - bornless"));
  f.find("library.folders.show")->click();
  auto* names = f.find<QListWidget>("library.folders");
  CHECK(names->isVisible());
  CHECK_FALSE(f.tree().isVisible());
  CHECK(names->count() == 6);
  CHECK(f.widget->toggleFolder("grid"));
  CHECK_FALSE(f.widget->toggleFolder("nothing"));
  f.shot("library-folders");
  emit names->itemClicked(names->item(0));
  CHECK(f.kept.back().foldersOff == std::set<std::string>{"grid", "particles"});
  CHECK(f.find<QLabel>("library.from")->text() == "From its folders: blobby");
  auto* tag = f.find<QComboBox>("library.tags");
  CHECK(tag->findData("particles") < 0);
  CHECK(tag->findData("slow") >= 0); // the user's own
  tag->setCurrentIndex(tag->findData("wire flower"));
  CHECK(f.widget->rows() == 5);
  f.find("library.folders.none")->click();
  CHECK(tag->currentData().toString().isEmpty()); // that tag is no more, so nothing is filtered by it
  CHECK(f.widget->rows() == 18);
  CHECK(f.find<QLabel>("library.from")->text() == "No tags from its folders");
  f.find("library.folders.all")->click();
  CHECK(f.kept.back().foldersOff.empty());
  f.find("library.folders.done")->click();
  CHECK(f.tree().isVisible());
  CHECK(f.edits.empty()); // nothing is ever written to a preset
}

TEST_CASE("the library's tag box gets shorter while one types, and filters when a tag is chosen", "[library][dock]") {
  Fixture f;
  f.fill();
  auto* tag = f.find<QComboBox>("library.tags");
  auto* list = tag->completer()->popup();
  const auto type = [&](int key, const QString& text) {
    QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier, text);
    QApplication::sendEvent(tag, &event);
  };
  tag->showPopup();
  CHECK(list->model()->rowCount() == tag->count());
  CHECK(list->grab().save(QStringLiteral(MILKDOBS_SHOT_DIR "/library-tag-list.png")));
  for (const char letter : {'f', 'l', 'o', 'w'}) {
    type(Qt::Key_A + (letter - 'a'), QString(QLatin1Char(letter)));
  }
  REQUIRE(list->model()->rowCount() == 1);
  CHECK(list->model()->index(0, 0).data().toString() == "wire flower");
  CHECK(f.widget->rows() == 18); // not yet
  type(Qt::Key_Return, {});
  CHECK(tag->currentData().toString() == "wire flower");
  CHECK(f.widget->rows() == 5);
  CHECK(f.cued.empty());
}

TEST_CASE("the library takes the filters of a source, and clears them", "[library][dock]") {
  Fixture f;
  f.fill();
  auto* search = f.find<QLineEdit>("library.search");
  auto* tag = f.find<QComboBox>("library.tags");
  auto* clear = f.find("library.filters.clear");
  CHECK_FALSE(clear->isEnabled());

  f.widget->showFolders(true);
  f.widget->setFilter({.text = "geiss", .show = core::LibraryTab::Favourites, .tag = "wire flower"});
  CHECK(f.tree().isVisible()); // the presets, not the folder names
  CHECK(search->text() == "geiss");
  CHECK(tag->currentText() == "wire flower");
  CHECK(f.widget->rows() == 1);
  CHECK(clear->isEnabled());
  f.shot("library-filtered");

  f.widget->setFilter({.tag = "crystal"}); // in place of the earlier ones, not on top of them
  CHECK(search->text().isEmpty());
  CHECK(f.widget->rows() == 2);

  // A source can name several tags, or one that no preset has. The box shows what filters, also after an edit.
  f.widget->setFilter({.tag = "particles, blobby"});
  CHECK(f.widget->rows() == 13); // either of them, as the source does
  CHECK(tag->currentText() == "particles, blobby");
  f.widget->setFilter({.tag = "gone"});
  CHECK(f.widget->rows() == 0);
  obs::LibraryChanges changes; // new facts: the tags are listed again
  auto& update = changes.updates.emplace_back();
  update.kind = obs::LibraryUpdate::Kind::Metadata;
  update.metadata = f.metadata;
  f.widget->apply(std::move(changes));
  CHECK(tag->currentText() == "gone");
  CHECK(f.widget->rows() == 0);

  search->setText("x");
  clear->click();
  CHECK(search->text().isEmpty());
  CHECK(tag->currentIndex() == 0);
  CHECK(f.widget->rows() == 18);
  CHECK_FALSE(clear->isEnabled());

  // Half a tag typed is cleared with the rest.
  search->setText("geiss");
  tag->lineEdit()->setText("flo");
  clear->click();
  CHECK(tag->currentText() == tag->itemText(0));
}

TEST_CASE("the groups' names keep apart, also in the narrowest dock", "[library][dock]") {
  Fixture f;
  f.fill();
  f.widget->setFloats(true);
  for (const int width : {380, 420}) {
    f.widget->resize(width, 960);
    f.shot(width == 380 ? "library-380" : "library-420");
    for (const char* name : {"folder", "author", "tag", "rating", "none"}) {
      auto* b = f.find(("library.group." + std::string(name)).c_str());
      INFO(width << " " << name << " " << b->width());
      CHECK(b->fontMetrics().horizontalAdvance(b->text()) + 16 <= b->width());
      CHECK(f.widget->rect().contains(QRect(b->mapTo(f.widget, QPoint()), b->size())));
    }
  }
}

TEST_CASE("the line under the title says where a cue goes", "[library][dock]") {
  Fixture f;
  f.fill();
  auto* status = f.find<QLabel>("library.status");
  auto* selected = f.find("library.reach.selected");
  auto* cursor = f.find("library.reach.cursor");
  CHECK(selected->text() == "Selected"); // the number is a badge
  CHECK_FALSE(selected->icon().isNull());
  CHECK(selected->accessibleDescription() == "2 rows");
  CHECK(cursor->accessibleDescription() == "0 rows");
  f.widget->setReach({0, {}, QStringLiteral("2 Overlay")});
  CHECK(cursor->accessibleDescription() == "1 row");
  f.widget->setReach({});
  CHECK(status->text() == "Select a row in the controller first");
  f.find("library.reach.cursor")->click();
  CHECK(status->text() == "Point at a row in the controller first");
  f.widget->setReach({0, {}, QStringLiteral("2 Overlay")});
  CHECK(status->text() == "Cues to: 2 Overlay");
  f.widget->selectRow(0);
  f.find("library.cue")->click();
  REQUIRE(f.cued.size() == 1);
  CHECK(f.cued[0].second);
  CHECK(status->text() == "Cued to 1");
  f.widget->setReach({0, {}, QStringLiteral("1 Background")});
  CHECK(status->text() == "Cued to 1"); // stays for a while
}

TEST_CASE("every control of the library can be hit, reached and named", "[library][dock]") {
  Fixture f;
  f.fill();
  f.widget->selectRow(0);
  f.widget->setFloats(true); // with its close button
  for (const bool panel : {false, true}) {
    f.widget->showFolders(panel);
    QApplication::processEvents();
    for (auto* control : f.widget->findChildren<QWidget*>()) {
      const bool ours = control->objectName().startsWith("library.") && control->objectName() != "library.logo";
      if (!ours || !control->isVisible() || qobject_cast<QLabel*>(control) != nullptr) {
        continue;
      }
      INFO(control->objectName().toStdString() << " " << control->width() << "x" << control->height());
      CHECK(control->width() >= obs::kMinTarget);
      CHECK(control->height() >= obs::kMinTarget);
      CHECK_FALSE(control->accessibleName().isEmpty());
      CHECK(control->focusPolicy() != Qt::NoFocus);
      CHECK(f.widget->rect().contains(QRect(control->mapTo(f.widget, QPoint()), control->size())));
    }
  }
  f.widget->showFolders(false);
  for (int i = 0; i < f.list().rows(); ++i) {
    CHECK(f.tree().heartRect(f.list().indexOf(i)).width() >= obs::kMinTarget);
  }
  CHECK(f.widget->minimumSizeHint().width() <= 420); // docs/06: the docks open at 420
}

// docs/11 T36, the part that needs no person: what a screen reader is told (QAccessible), and the keyboard.
namespace {

/// What Tab visits in `window`, in order.
std::vector<QWidget*> libraryTabStops(QWidget& window) {
  std::vector<QWidget*> out;
  for (QWidget* w = window.nextInFocusChain(); w != &window; w = w->nextInFocusChain()) {
    if ((w->focusPolicy() & Qt::TabFocus) != 0 && w->focusProxy() == nullptr && w->isVisibleTo(&window) &&
        w->isEnabled()) {
      out.push_back(w);
    }
  }
  return out;
}

} // namespace

TEST_CASE("T36: every Tab stop of the library has a name and a state a screen reader can say", "[library][dock][t36]") {
  Fixture f;
  f.fill();
  f.choose(idOf("Particles/Blobby", "geite' - bornless"));
  for (const bool panel : {false, true}) {
    f.widget->showFolders(panel);
    QApplication::processEvents();
    const auto stops = libraryTabStops(*f.widget);
    CHECK(stops.size() >= (panel ? 4U : 18U));
    for (auto* control : stops) {
      INFO(control->metaObject()->className() << " " << control->objectName().toStdString());
      QAccessibleInterface* face = QAccessible::queryAccessibleInterface(control);
      REQUIRE(face != nullptr);
      CHECK_FALSE(face->text(QAccessible::Name).isEmpty());
      CHECK(face->state().focusable);
      if (auto* b = qobject_cast<QAbstractButton*>(control); b != nullptr && b->isCheckable()) {
        CHECK(face->state().checkable);
        CHECK(static_cast<bool>(face->state().checked) == b->isChecked());
      } else if (auto* combo = qobject_cast<QComboBox*>(control)) {
        CHECK(face->text(QAccessible::Value) == combo->currentText());
      }
    }
  }
}

TEST_CASE("T36: a preset's row and a folder's row say in words what they show", "[library][dock][t36]") {
  Fixture f;
  f.fill();
  const std::string bornless = idOf("Particles/Blobby", "geite' - bornless");
  f.choose(bornless);
  const QString row = f.tree().currentIndex().data(Qt::AccessibleTextRole).toString();
  CHECK(row.contains("bornless"));
  CHECK(row.contains("Favourite"));
  CHECK(row.contains("4 stars"));

  f.widget->showFolders(true);
  auto* list = f.find<QListWidget>("library.folders");
  REQUIRE(list->count() > 1);
  const auto said = [&](int i) {
    QAccessibleInterface* face = QAccessible::queryAccessibleInterface(list);
    REQUIRE(face != nullptr);
    QAccessibleInterface* item = face->child(i);
    REQUIRE(item != nullptr);
    return std::pair(item->text(QAccessible::Name), static_cast<bool>(item->state().checked));
  };
  CHECK(said(0).second); // in use
  const std::string name = list->item(0)->data(Qt::AccessibleTextRole).toString().toStdString();
  CHECK_FALSE(said(0).first.isEmpty());
  REQUIRE(f.widget->toggleFolder(list->item(0)->text().isEmpty() ? name.substr(0, name.find(',')) : name));
  CHECK_FALSE(said(0).second);
}

TEST_CASE("T36: Tab goes through the library from the top down", "[library][dock][t36]") {
  Fixture f;
  f.fill();
  f.choose(idOf("Particles/Blobby", "geite' - bornless"));
  for (const bool panel : {false, true}) {
    f.widget->showFolders(panel);
    QApplication::processEvents();
    QWidget* last = nullptr;
    for (auto* w : libraryTabStops(*f.widget)) {
      if (last != nullptr) {
        const QPoint a = last->mapTo(f.widget, last->rect().center());
        const QPoint b = w->mapTo(f.widget, w->rect().center());
        const bool sameLine = std::abs(b.y() - a.y()) <= obs::kMinTarget / 2;
        INFO(last->objectName().toStdString() << " then " << w->objectName().toStdString());
        CHECK((sameLine ? b.x() > a.x() : b.y() > a.y()));
      }
      last = w;
    }
  }
}

TEST_CASE("T36: the keyboard cues, marks a favourite and searches without a mouse", "[library][dock][t36]") {
  Fixture f;
  f.fill();
  f.choose(idOf("Particles/Blobby", "geite' - bornless"));
  const auto type = [](QWidget* to, int key) {
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(to, &down);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(to, &up);
  };
  type(&f.tree(), Qt::Key_Return);
  CHECK(f.cued.size() == 1);
  type(f.find("library.favourite"), Qt::Key_Space); // the rows' hearts are for the mouse: this is the keyboard's
  CHECK_FALSE(f.edits.empty());
  auto* search = f.find<QLineEdit>("library.search");
  search->setText("plasmic");
  type(search, Qt::Key_Return);
  CHECK(f.cued.size() == 2);
}
