// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/ControllerDock.h"

#include <QClipboard>
#include <QDockWidget>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMainWindow>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <string>
#include <util/platform.h>
#include <utility>

#include "CuePreviewSource.h"
#include "Runtime.h"
#include "dock/LibraryDock.Store.h"
#include "dock/LibraryDock.h"
#include "dock/RackWidget.h"
#include "dock/SourceDisplay.h"
#include "dock/TallyWatch.h"
#include "logic/AdapterLogic.h"

namespace milkdobs::obs {

namespace {

/// The dock's view preferences, per scene collection. Persisted: never rename (proposed, docs/06).
constexpr const char* kSaveKey = "milkdobs_dock_v1";
constexpr int kFirstWidth = 420; // docs/06: opens narrow, in a window of its own
constexpr int kFirstHeight = 960;

bool addAudioChoice(void* param, obs_source_t* source) {
  const std::uint32_t flags = obs_source_get_output_flags(source);
  const char* id = obs_source_get_unversioned_id(source);
  if ((flags & OBS_SOURCE_AUDIO) == 0 || (id != nullptr && std::strcmp(id, "milkdobs_visualizer") == 0)) {
    return true;
  }
  const char* name = obs_source_get_name(source);
  static_cast<std::vector<AudioChoice>*>(param)->push_back(
      AudioChoice{obs_source_get_uuid(source), name != nullptr ? name : "?"});
  return true;
}

QDockWidget* controllerDock();
void floatBesideWindow(QDockWidget* dock);

class ObsDockHost final : public DockHost {
public:
  [[nodiscard]] QString text(const char* key) const override { return QString::fromUtf8(obs_module_text(key)); }
  [[nodiscard]] std::int64_t nowNs() const override { return static_cast<std::int64_t>(os_gettime_ns()); }

  [[nodiscard]] std::vector<core::RackStrip> strips(bool previewMatters) override {
    obs_scene_t* preview = nullptr;
    obs_source_t* previewSource = nullptr;
    if (previewMatters && obs_frontend_preview_program_mode_active()) {
      previewSource = obs_frontend_get_current_preview_scene();
      preview = obs_scene_from_source(previewSource);
    }
    std::vector<core::RackStrip> out;
    const auto endpoints = Runtime::instance().strips();
    for (const auto& info : Runtime::instance().bus().strips()) {
      const auto endpoint =
          std::find_if(endpoints.begin(), endpoints.end(), [&](const auto& e) { return e.first == info.id; });
      obs_source_t* source = obs_get_source_by_uuid(info.id.c_str());
      // A removed source is a ghost already, though a reference may keep it alive: holding it for a picture would
      // keep it so.
      if (endpoint == endpoints.end() || source == nullptr || obs_source_removed(source)) {
        obs_source_release(source);
        continue;
      }
      core::RackStrip strip;
      strip.info = info;
      strip.snapshot = endpoint->second->snapshot();
      strip.snapshot.position = info.position;
      const char* name = obs_source_get_name(source);
      core::copySnapshotText(strip.snapshot.name, name != nullptr ? name : "");
      strip.snapshot.tally = core::tallyOf(obs_source_active(source), obs_source_showing(source));
      strip.inPreviewScene =
          preview != nullptr && name != nullptr && obs_scene_find_source_recursive(preview, name) != nullptr;
      obs_source_release(source);
      const auto status = static_cast<SourceStatus>(strip.snapshot.status);
      strip.failed = statusBlocksPicture(status);
      if (status != SourceStatus::Ok && status != SourceStatus::InteropFallback) { // the fallback lasts: not news
        strip.statusText = endpoint->second->statusText();
        if (strip.statusText.empty()) {
          strip.statusText = std::string(statusName(status));
        }
      }
      out.push_back(std::move(strip));
    }
    obs_source_release(previewSource);
    return out;
  }

  [[nodiscard]] core::MasterState master() override { return Runtime::instance().bus().master(); }
  [[nodiscard]] core::ClockView leaderClock(std::int64_t nowNs) override {
    return Runtime::instance().leaderClock(nowNs);
  }
  core::Result submit(const core::Command& command) override { return Runtime::instance().bus().submit(command); }

  [[nodiscard]] std::vector<AudioChoice> audioInputs() override {
    std::vector<AudioChoice> out{{"none", obs_module_text("MilkDOBS.None")}};
    for (int mix = 1; mix <= 6; ++mix) {
      out.push_back({"mix:" + std::to_string(mix),
                     std::string(obs_module_text("MilkDOBS.MixTrack")) + " " + std::to_string(mix)});
    }
    obs_enum_sources(&addAudioChoice, &out);
    return out;
  }

  [[nodiscard]] RowSettings settingsOf(const core::StripId& id) override {
    RowSettings out;
    if (obs_source_t* source = obs_get_source_by_uuid(id.c_str())) {
      obs_data_t* data = obs_source_get_settings(source);
      out.audioId = obs_data_get_string(data, "audio_source_uuid");
      out.intervalBars = static_cast<int>(obs_data_get_int(data, "interval_bars"));
      out.intervalSeconds = obs_data_get_double(data, "interval_seconds");
      obs_data_release(data);
      obs_source_release(source);
    }
    for (const auto& [strip, endpoint] : Runtime::instance().strips()) {
      if (strip == id && endpoint) {
        if (const auto tags = endpoint->presetTags()) {
          out.tags = *tags;
        }
      }
    }
    return out;
  }

  [[nodiscard]] std::string livePresetOf(const core::StripId& id) override {
    for (const auto& [strip, endpoint] : Runtime::instance().strips()) {
      if (strip == id && endpoint) {
        return endpoint->livePath();
      }
    }
    return {};
  }
  [[nodiscard]] PresetFacts presetFacts(const std::string& preset) override {
    return LibraryStore::instance().factsOf(preset);
  }
  void copyText(const QString& text) override { QGuiApplication::clipboard()->setText(text); }

  void nameAudioInput(const core::StripId& id, const std::string& name) override {
    if (obs_source_t* source = obs_get_source_by_uuid(id.c_str())) {
      obs_data_t* data = obs_data_create();
      obs_data_set_string(data, "audio_source_name", name.c_str());
      obs_source_update(source, data);
      obs_data_release(data);
      obs_source_release(source);
    }
  }

  [[nodiscard]] QWidget* createDisplay(QWidget* parent, const std::string& uuid, int maxFps) override {
    return createSourceDisplay(parent, uuid, maxFps);
  }

  [[nodiscard]] QWidget* createCueDisplay(QWidget* parent, const std::string& uuid, int maxFps) override {
    obs_source_t* preview = createCuePreview(uuid);
    if (preview == nullptr) {
      return nullptr;
    }
    cueUuid_ = obs_source_get_uuid(preview);
    QWidget* display = createSourceDisplay(parent, cueUuid_, maxFps);
    if (display == nullptr) {
      obs_source_release(preview);
      return nullptr;
    }
    // The display holds only a weak reference: the preview lives exactly as long as the widget.
    QObject::connect(display, &QObject::destroyed, [preview] { obs_source_release(preview); });
    return display;
  }

  /// Test hook: OBS's own screenshot of the newest cue preview, saved like any other. False when there is none.
  bool screenshotCue() {
    obs_source_t* preview = cueUuid_.empty() ? nullptr : obs_get_source_by_uuid(cueUuid_.c_str());
    if (preview == nullptr) {
      return false;
    }
    obs_frontend_take_source_screenshot(preview);
    obs_source_release(preview);
    return true;
  }

  void focusLibrary() override {
    auto* dock = showLibraryDock();
    if (auto* search = dock != nullptr ? dock->findChild<QLineEdit*>() : nullptr) {
      search->setFocus(Qt::ShortcutFocusReason);
    }
  }

  void showInLibrary(const core::PresetFilter& filter) override {
    setLibraryFilter(filter);
    showLibraryDock();
  }

  [[nodiscard]] bool floating() override {
    const auto* dock = controllerDock();
    return dock != nullptr && dock->isFloating();
  }

  void setFloating(bool on) override {
    auto* dock = controllerDock();
    auto* window = qobject_cast<QMainWindow*>(static_cast<QWidget*>(obs_frontend_get_main_window()));
    if (dock == nullptr || window == nullptr || dock->isFloating() == on) {
      return;
    }
    if (on) {
      floatBesideWindow(dock);
      return;
    }
    if (window->dockWidgetArea(dock) == Qt::NoDockWidgetArea) {
      window->addDockWidget(Qt::RightDockWidgetArea, dock);
    }
    dock->setFloating(false); // where it was docked last, or at the right side
    window->resizeDocks({dock}, {kFirstWidth}, Qt::Horizontal);
  }

private:
  static QDockWidget* showLibraryDock() {
    auto* window = static_cast<QWidget*>(obs_frontend_get_main_window());
    auto* dock = window != nullptr ? window->findChild<QDockWidget*>(QStringLiteral("milkdobs_library")) : nullptr;
    if (dock != nullptr) {
      dock->show();
      dock->raise(); // in front of the docks it shares a tab bar with
      if (dock->isFloating()) {
        dock->activateWindow();
      }
    }
    return dock;
  }

  std::string cueUuid_; // of the newest cue preview
};

std::unique_ptr<ObsDockHost> gHost;
QPointer<RackWidget> gRack; // OBS's window owns the widget

/// Test hook, T31 "within 1 UI tick": sampled far faster than the rack ticks, on the thread the rack is on.
struct Watching {
  TallyWatch watch;
  QTimer timer;
};
std::unique_ptr<Watching> gWatch;

QDockWidget* dockOf(QWidget* widget) {
  for (QWidget* w = widget != nullptr ? widget->parentWidget() : nullptr; w != nullptr; w = w->parentWidget()) {
    if (auto* dock = qobject_cast<QDockWidget*>(w)) {
      return dock;
    }
  }
  return nullptr;
}

QDockWidget* controllerDock() {
  return dockOf(gRack.data());
}

/// A window of its own over the right part of OBS's window, all of it on that screen: Windows paints nothing beyond
/// the edge.
void floatBesideWindow(QDockWidget* dock) {
  auto* window = static_cast<QWidget*>(obs_frontend_get_main_window());
  if (window == nullptr) {
    return;
  }
  constexpr int kGap = 16;
  constexpr int kTitle = 40; // the window's own title bar, which is not part of the dock's size
  const QRect screen = window->screen()->availableGeometry();
  const QRect owner = window->frameGeometry().intersected(screen);
  const QRect around = owner.isEmpty() ? screen : owner;
  const int height = std::min(kFirstHeight, screen.height() - kTitle - 2 * kGap);
  const int x = std::clamp(around.right() - kFirstWidth - kGap, screen.left(), screen.right() - kFirstWidth);
  const int y = std::clamp(around.top() + 3 * kTitle, screen.top(), screen.bottom() - height - kTitle);
  dock->setFloating(true);
  dock->resize(kFirstWidth, height);
  dock->move(x, y);
}

// ---- First time ---------------------------------------------------------------------------------------------------

/// The first time the dock is ever shown it is a floating window (D41). After that OBS restores what the user chose; a
/// marker in the module's config folder says that it has happened. ("controller-placed", from before D41, said that the
/// dock had been docked at the side: that was our choice, not the user's.)
/// A show that is over at once does not count: OBS shows and hides every dock when it starts without a saved layout.
void placeOnFirstShow() {
  static bool placed = false;
  if (placed) {
    return;
  }
  QTimer::singleShot(0, gRack.data(), [] { // not from inside the dock's own show event
    if (placed || !gRack->isVisible()) {
      return;
    }
    placed = true;
    char* marker = obs_module_config_path("controller-floated");
    if (marker == nullptr) {
      return;
    }
    if (!os_file_exists(marker)) {
      if (char* folder = obs_module_config_path("")) {
        os_mkdirs(folder);
        bfree(folder);
      }
      os_quick_write_utf8_file(marker, "1", 1, false);
      if (auto* dock = controllerDock()) {
        floatBesideWindow(dock);
      }
    }
    bfree(marker);
  });
}

// ---- Scene collections --------------------------------------------------------------------------------------------

void onSaveLoad(obs_data_t* collection, bool saving, void*) {
  if (gRack == nullptr) {
    return;
  }
  if (saving) {
    const ViewPrefs prefs = gRack->viewPrefs();
    obs_data_t* mine = obs_data_create();
    obs_data_set_string(mine, "view_filter", std::string(viewFilterName(prefs.filter)).c_str());
    obs_data_set_bool(mine, "program_first", prefs.programFirst);
    obs_data_set_int(mine, "thumbnail_fps", prefs.thumbnailFps);
    obs_data_t* off = obs_data_create();
    for (const auto& id : prefs.noCuePreview) {
      obs_data_set_bool(off, id.c_str(), true);
    }
    obs_data_set_obj(mine, "cue_preview_off", off);
    obs_data_release(off);
    obs_data_set_obj(collection, kSaveKey, mine);
    obs_data_release(mine);
    return;
  }
  ViewPrefs prefs; // the defaults, for a collection that was never saved with the dock
  if (obs_data_t* mine = obs_data_get_obj(collection, kSaveKey)) {
    prefs.filter = parseViewFilter(obs_data_get_string(mine, "view_filter"));
    prefs.programFirst = obs_data_get_bool(mine, "program_first");
    const auto fps = static_cast<int>(obs_data_get_int(mine, "thumbnail_fps"));
    if (fps != 0) {
      prefs.thumbnailFps = fps; // clamped by the widget
    }
    if (obs_data_t* off = obs_data_get_obj(mine, "cue_preview_off")) {
      for (obs_data_item_t* item = obs_data_first(off); item != nullptr; obs_data_item_next(&item)) {
        if (obs_data_item_get_bool(item)) {
          prefs.noCuePreview.insert(obs_data_item_get_name(item));
        }
      }
      obs_data_release(off);
    }
    obs_data_release(mine);
  }
  gRack->setViewPrefs(prefs);
}

void onFrontendEvent(enum obs_frontend_event event, void*) {
  if (gRack == nullptr) {
    return;
  }
  switch (event) {
    case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING: // before the old collection is saved: keep its preferences
    case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:  // after the new one has loaded its own
      gRack->reset(); // pictures hold their sources, and the old rows are not this collection's
      break;
    case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP: // after the save, before the next load, which a new one has not
      gRack->forgetCollection();
      break;
    case OBS_FRONTEND_EVENT_EXIT:
      gWatch.reset();
      gRack->stop();
      break;
    default:
      break;
  }
}

// ---- Test hook ----------------------------------------------------------------------------------------------------

/// What OBS says of a strip's source now, in the row's words; empty when there is no such source.
QString tallyByObs(const core::StripId& id, bool* active = nullptr, bool* showing = nullptr) {
  obs_source_t* source = obs_get_source_by_uuid(id.c_str());
  if (source == nullptr || obs_source_removed(source)) {
    obs_source_release(source);
    return {};
  }
  const bool isActive = obs_source_active(source);
  const bool isShowing = obs_source_showing(source);
  obs_source_release(source);
  if (active != nullptr) {
    *active = isActive;
  }
  if (showing != nullptr) {
    *showing = isShowing;
  }
  const auto tally = core::tallyOf(isActive, isShowing);
  return gHost->text(tally == core::StripSnapshot::Tally::Program   ? "MilkDOBS.Dock.Program"
                     : tally == core::StripSnapshot::Tally::Preview ? "MilkDOBS.Dock.Preview"
                                                                    : "MilkDOBS.Dock.Off");
}

/// T30, T31: every row as it is on screen next to what OBS says, and the dock's preferences.
void logRows(const std::string& label) {
  int ghosts = 0;
  int rows = 0;
  for (const auto& row : gRack->shownRows()) {
    bool active = false;
    bool showing = false;
    const QString truth = tallyByObs(row.id, &active, &showing);
    truth.isEmpty() ? ++ghosts : ++rows;
    blog(LOG_INFO, "[milkdobs] test: row [%s] pos=%u uuid=%s ghost=%d shown=%s obs=%s active=%d showing=%d title=%s",
         label.c_str(), row.position, row.id.c_str(), truth.isEmpty() ? 1 : 0, row.tally.toUtf8().constData(),
         truth.isEmpty() ? "-" : truth.toUtf8().constData(), active ? 1 : 0, showing ? 1 : 0,
         row.title.toUtf8().constData());
  }
  std::vector<std::string> sources;
  obs_enum_sources(
      [](void* param, obs_source_t* source) {
        const char* id = obs_source_get_unversioned_id(source);
        if (id != nullptr && std::strcmp(id, "milkdobs_visualizer") == 0 && !obs_source_removed(source)) {
          static_cast<std::vector<std::string>*>(param)->push_back(obs_source_get_uuid(source));
        }
        return true;
      },
      &sources);
  std::string uuids;
  for (const auto& uuid : sources) {
    uuids += (uuids.empty() ? "" : ",") + uuid;
  }
  const ViewPrefs prefs = gRack->viewPrefs();
  const core::MasterState master = gHost->master();
  blog(LOG_INFO,
       "[milkdobs] test: rows [%s] rows=%d ghosts=%d view=%s program_first=%d fps=%d preview_off=%zu reach=%s "
       "crossfade=%.3f studio=%d sources=%s",
       label.c_str(), rows, ghosts, std::string(viewFilterName(prefs.filter)).c_str(), prefs.programFirst ? 1 : 0,
       prefs.thumbnailFps, prefs.noCuePreview.size(), std::string(core::masterReachName(master.reach)).c_str(),
       master.crossfade, obs_frontend_preview_program_mode_active() ? 1 : 0, uuids.c_str());
}

void sampleTally() {
  if (gRack == nullptr || gWatch == nullptr) {
    return;
  }
  for (const auto& row : gRack->shownRows()) {
    const QString truth = tallyByObs(row.id);
    if (!truth.isEmpty()) {
      gWatch->watch.sample(row.id, truth.toStdString(), row.tally.toStdString(), gRack->ticks());
    }
  }
}

bool watchTally(bool on) {
  if (on) {
    gWatch = std::make_unique<Watching>();
    gWatch->timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&gWatch->timer, &QTimer::timeout, &sampleTally);
    gWatch->timer.start(2);
    return true;
  }
  if (gWatch == nullptr) {
    return false;
  }
  const TallyWatch::Result result = gWatch->watch.result();
  blog(LOG_INFO, "[milkdobs] test: watch changes=%llu max_lag_ticks=%llu behind=%llu ticks=%llu",
       static_cast<unsigned long long>(result.changes), static_cast<unsigned long long>(result.maxLag),
       static_cast<unsigned long long>(result.behind), static_cast<unsigned long long>(gRack->ticks()));
  gWatch.reset();
  return true;
}

/// "size.900x700": floats the dock at that size, to see the columns of a wide one.
bool resizeDock(const std::string& size) {
  const QStringList parts = qs(size).split(QLatin1Char('x'));
  const int width = parts.size() == 2 ? parts[0].toInt() : 0;
  const int height = parts.size() == 2 ? parts[1].toInt() : 0;
  auto* dock = dockOf(gRack.data());
  if (dock == nullptr || width < 200 || height < 200) {
    return false;
  }
  dock->setFloating(true);
  dock->resize(width, height);
  if (const QScreen* screen = dock->screen()) { // all of it on the screen, or rows off its edge draw no pictures (T35)
    dock->move(screen->availableGeometry().topLeft() + QPoint(16, 8));
  }
  return true;
}

void runTest(const std::string& verb, const std::string& text) {
  if (gRack == nullptr) {
    blog(LOG_WARNING, "[milkdobs] test: dock %s FAILED: there is no dock", verb.c_str());
    return;
  }
  bool ok = false;
  if (verb == "show") {
    if (auto* dock = dockOf(gRack.data())) {
      dock->show();
      ok = true;
    }
  } else if (verb == "hide") {
    if (auto* dock = dockOf(gRack.data())) {
      dock->hide();
      ok = true;
    }
  } else if (verb == "rows") {
    logRows(text);
    ok = true;
  } else if (verb == "watch") {
    ok = watchTally(text == "on");
  } else if (verb == "shot") {
    const QString folder = qEnvironmentVariable("MILKDOBS_TEST_SHOTS");
    ok = !folder.isEmpty() && gRack->grab().save(folder + QStringLiteral("/%1.png").arg(qs(text)));
  } else if (verb == "press") {
    ok = text.rfind("size.", 0) == 0 ? resizeDock(text.substr(5))
         : text == "cue.screenshot"   ? gHost->screenshotCue()
                                      : gRack->press(text);
  } else if (verb == "set") {
    const auto space = text.find(' ');
    ok = space != std::string::npos && gRack->set(text.substr(0, space), std::strtod(text.c_str() + space, nullptr));
  }
  blog(ok ? LOG_INFO : LOG_WARNING,
       "[milkdobs] test: dock %s %s %s (%dx%d) %s at %d,%d",
       verb.c_str(),
       text.c_str(),
       ok ? "done" : "FAILED",
       gRack->width(),
       gRack->height(),
       gHost->floating() ? "floating" : "docked",
       gRack->mapToGlobal(QPoint()).x(),
       gRack->mapToGlobal(QPoint()).y());
}

} // namespace

void createControllerDock() {
  if (obs_frontend_get_main_window() == nullptr) {
    return;
  }
  gHost = std::make_unique<ObsDockHost>();
  auto* rack = new RackWidget(*gHost);
  if (!obs_frontend_add_dock_by_id("milkdobs_controller", obs_module_text("MilkDOBS.Dock.Title"), rack)) { // persisted
    blog(LOG_WARNING, "[milkdobs] the controller dock could not be added");
    delete rack;
    gHost.reset();
    return;
  }
  gRack = rack;
  rack->onShow = [] { placeOnFirstShow(); };
  obs_frontend_add_event_callback(onFrontendEvent, nullptr);
  obs_frontend_add_save_callback(onSaveLoad, nullptr);
}

void destroyControllerDock() {
  if (gHost == nullptr) {
    return;
  }
  obs_frontend_remove_save_callback(onSaveLoad, nullptr);
  obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
  gWatch.reset();
  if (gRack != nullptr) {
    gRack->stop(); // OBS closed without its exit event; the code behind the widget is about to go
    delete gRack.data();
  }
  gHost.reset();
}

std::vector<std::string> selectedStrips() {
  return gRack != nullptr ? gRack->selection() : std::vector<std::string>{};
}

void testControllerDock(const std::string& verb, const std::string& text) {
  using Job = std::pair<std::string, std::string>;
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::unique_ptr<Job> job(static_cast<Job*>(param));
        runTest(job->first, job->second);
      },
      new Job(verb, text),
      false); // no waiting: the UI thread may be waiting for this one to stop
}

} // namespace milkdobs::obs
