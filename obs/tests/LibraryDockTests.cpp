// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library list, timed with a pack the size of Cream of the Crop (9,795 presets). Runs on Qt's
// "minimal" platform: no window reaches the desktop. MILKDOBS_TEST_PRESET_PACK=<folder> times that
// folder as well (read only).

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QMimeData>
#include <QScrollBar>
#include <QTabBar>
#include <QTreeView>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include "dock/LibraryDock.Widget.h"

using namespace milkdobs;
namespace fs = std::filesystem;

namespace {

constexpr int kPack = 9795;
// Generous against a loaded build machine; the measured times are printed.
constexpr double kKeystrokeMs = 100.0;
constexpr double kNewScanMs = 500.0;

struct TempPack {
  fs::path path =
      fs::temp_directory_path() / ("mdo-pack-" + std::to_string(std::random_device{}()));
  TempPack() {
    static constexpr const char* kFolders[] = {
        "Dancer", "Drawing", "Fractal", "Geometric", "Hypnotic", "Particles"};
    static constexpr const char* kWords[] = {
        "Sea", "Lotus", "Pulse", "Shift", "Grid", "Ember", "Aurora"};
    for (const char* folder : kFolders) {
      fs::create_directories(path / folder);
    }
    for (int i = 0; i < kPack; ++i) {
      std::ofstream(path / kFolders[i % 6] /
                    ("Geiss + Flexi - " + std::string(kWords[i % 7]) + " " + kWords[(i / 7) % 7] +
                     " " + std::to_string(i) + ".milk"));
    }
  }
  ~TempPack() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

template<typename F> double timed(F&& work) {
  QElapsedTimer timer;
  timer.start();
  work();
  QCoreApplication::processEvents();
  return static_cast<double>(timer.nsecsElapsed()) / 1e6;
}

void exercise(const std::string& folder, int expected) {
  obs::LibraryStore store;
  store.open("");

  std::string cued;
  obs::LibraryWidget widget({[](const char* key) {
                               return std::string(key) == "Count" ? QStringLiteral("%1 of %2")
                                                                  : QString::fromUtf8(key);
                             },
                             [&](const std::string& preset, bool) {
                               cued = preset;
                               return QString();
                             },
                             [&](const core::Command& command) {
                               store.edit(command.verb, command.args);
                               return true;
                             }});
  widget.resize(600, 500);
  widget.show();

  const double asked = timed([&] { store.scan({folder}, ""); });
  CHECK(asked < 20.0); // the UI thread only queues the scan
  store.flush();
  CHECK(store.scanThread() != std::this_thread::get_id());
  auto changes = store.take();
  REQUIRE(changes.model);
  const double scanMs = changes.scanMs;
  const double shown = timed([&] {
    widget.apply(std::move(changes));
    (void)widget.grab();
  });
  CHECK(widget.rows() == expected);
  CHECK(shown < kNewScanMs);

  auto* search = widget.findChild<QLineEdit*>("library.search");
  auto* tabs = widget.findChild<QTabBar*>("library.tab");
  auto* sort = widget.findChild<QComboBox*>("library.sort");
  auto* view = widget.findChild<QTreeView*>("library.list");
  REQUIRE((search && tabs && sort && view));

  double worstKey = 0.0;
  const auto step = [&](auto&& work) {
    worstKey = std::max(worstKey, timed([&] {
                          work();
                          (void)widget.grab();
                        }));
  };
  for (const QString& text : {QStringLiteral("g"),
                              QStringLiteral("ge"),
                              QStringLiteral("geiss"),
                              QStringLiteral("geiss se"),
                              QStringLiteral("geiss sea 1"),
                              QString()}) {
    step([&] { search->setText(text); });
  }
  for (int i = 0; i < sort->count(); ++i) {
    step([&] { sort->setCurrentIndex(i); });
  }
  for (int i = tabs->count() - 1; i >= 0; --i) {
    step([&] { tabs->setCurrentIndex(i); });
  }
  auto* bar = view->verticalScrollBar();
  for (int i = 0; i <= 10; ++i) {
    step([&] { bar->setValue(bar->maximum() * i / 10); });
  }
  CHECK(worstKey < kKeystrokeMs);

  widget.selectRow(expected - 1);
  const std::string last = widget.currentPreset();
  REQUIRE_FALSE(last.empty());
  CHECK(widget.cueCurrent());
  CHECK(cued == last);
  const auto* model = view->model();
  std::unique_ptr<QMimeData> drag(model->mimeData({model->index(expected - 1, 1)}));
  REQUIRE(drag);
  CHECK(drag->data("application/x-milkdobs-preset").toStdString() == last);

  // Playing a preset updates the list without losing the selection.
  store.notePrepared(last, 312.0F);
  store.notePlayed(widget.presetAt(0));
  store.rate(widget.presetAt(1), 5);
  store.flush();
  const double update = timed([&] {
    widget.apply(store.take());
    (void)widget.grab();
  });
  CHECK(update < kKeystrokeMs);
  CHECK(widget.currentPreset() == last);

  // Hearts: a click in the first column or the button; a double click there does not cue.
  auto* heart = widget.findChild<QAbstractButton*>("library.favourite");
  REQUIRE(heart);
  const auto sync = [&] {
    store.flush();
    widget.apply(store.take());
  };
  const std::string first = widget.presetAt(2); // `last` heads the list now: it was prepared
  cued.clear();
  REQUIRE(first != last);
  emit view->clicked(model->index(2, 0));
  emit view->doubleClicked(model->index(2, 0));
  CHECK(cued.empty());
  sync();
  CHECK(store.infoOf(first).favourite);
  CHECK(model->index(2, 0).data().toString() == QStringLiteral("\u2665"));
  CHECK_FALSE(heart->isChecked()); // the current row is another one
  heart->click();
  sync();
  CHECK(heart->isChecked());
  CHECK(store.infoOf(last).favourite);
  tabs->setCurrentIndex(static_cast<int>(core::LibraryTab::Favourites));
  CHECK(widget.rows() == 2);
  widget.selectRow(0);
  heart->click();
  sync();
  CHECK(widget.rows() == 1);
  CHECK_FALSE(heart->isEnabled()); // the row it stood for has left this tab
  emit view->clicked(model->index(0, 1)); // the other columns only select
  sync();
  CHECK(widget.rows() == 1);

  tabs->setCurrentIndex(static_cast<int>(core::LibraryTab::Rated));
  CHECK(widget.rows() == 1);
  tabs->setCurrentIndex(static_cast<int>(core::LibraryTab::All));

  // Stars and tags of the chosen preset, whether or not it plays anywhere.
  auto* box = widget.findChild<QLineEdit*>("library.tagedit");
  auto* three = widget.findChild<QAbstractButton*>("library.rate3");
  REQUIRE((box && three));
  widget.selectRow(5);
  const std::string chosen = widget.currentPreset();
  three->click();
  sync();
  CHECK(widget.currentPreset() == chosen);
  CHECK(store.infoOf(chosen).rating == 3);
  CHECK(three->isChecked());
  CHECK_FALSE(widget.findChild<QAbstractButton*>("library.rate4")->isChecked());
  box->setText("Techno, calm");
  box->setModified(true); // as typing does
  store.rate(widget.presetAt(9), 1); // something else changes meanwhile
  sync();
  CHECK(box->text() == QStringLiteral("Techno, calm"));
  widget.selectRow(6); // the words still belong to the preset they were typed for
  emit box->editingFinished();
  sync();
  CHECK(store.infoOf(chosen).tags == std::vector<std::string>{"calm", "techno"});
  CHECK(store.infoOf(widget.currentPreset()).tags.empty());
  CHECK(box->text().isEmpty()); // row 6 has none
  widget.selectRow(5);
  CHECK(box->text().toStdString() == core::PresetMetadata::joinTags({"calm", "techno"}));
  box->setText("calm");
  box->setModified(true);
  emit box->editingFinished();
  three->click(); // the same star again clears it
  sync();
  CHECK(store.infoOf(chosen).tags == std::vector<std::string>{"calm"});
  CHECK(store.infoOf(chosen).rating == 0);
  tabs->setCurrentIndex(static_cast<int>(core::LibraryTab::Recent));
  CHECK(widget.rows() == 1);

  std::printf("library %d presets: scan %.0f ms (loader), queueing it %.2f ms, first show %.0f ms, "
              "worst keystroke/sort/tab/scroll %.1f ms, live update %.1f ms\n",
              expected,
              scanMs,
              asked,
              shown,
              worstKey,
              update);
}

} // namespace

TEST_CASE("The library list stays responsive with a pack of 9,795 presets", "[library][timing]") {
  const TempPack pack;
  const auto s = pack.path.generic_u8string();
  exercise({reinterpret_cast<const char*>(s.data()), s.size()}, kPack);
  if (const std::string real = qEnvironmentVariable("MILKDOBS_TEST_PRESET_PACK").toStdString();
      !real.empty()) {
    const auto count = obs::scanPresetFolders({real}, "").size();
    REQUIRE(count > 0);
    exercise(real, static_cast<int>(count));
  }
}

int main(int argc, char* argv[]) {
  qputenv("QT_QPA_PLATFORM",
          "minimal"); // set here too, so that running the exe by hand opens no window
  QApplication app(argc, argv);
  return Catch::Session().run(argc, argv);
}
