// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A live picture of an OBS source in a Qt widget (docs/06 "Thumbnails"): an obs_display on the widget's own native window,
// drawn on OBS's graphics thread, no readback.
//
// - The frame cap: a display draws once and switches itself off; a timer switches it on again. Between those frames OBS
//   skips it altogether, present included.
// - The display exists only while some of the widget can be seen. The same timer notices scrolling, a covered dock tab and
//   a minimised window; hiding ends it at once.
// - It does not mark the source as showing: that would put a false PVW tally on every strip and make hidden strips
//   render. A strip that OBS does not show keeps its last picture.
// - The rate can be changed later: setProperty("maxFps", n).

#include "SourceDisplay.h"

#include <obs-module.h>
#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
#endif

#include <QAbstractScrollArea>
#include <QEvent>
#include <QImage>
#include <QPlatformSurfaceEvent>
#include <QTimer>
#include <QVariant>
#include <QWidget>
#include <QWindow>
#if !defined(_WIN32) && !defined(__APPLE__)
#include <QGuiApplication>
#include <QLibraryInfo>
#include <QVersionNumber>
#include <qpa/qplatformnativeinterface.h>
#endif

#include <algorithm>
#include <mutex>

#include "logic/DisplayLogic.h"

namespace milkdobs::obs {

namespace {

constexpr const char* kFpsProperty = "maxFps";

/// The native window as OBS wants it, like OBS's own displays (frontend/widgets/OBSQTDisplay.cpp). False: none to draw on.
bool setWindow(gs_window& out, [[maybe_unused]] QWindow* window, WId id) {
#if defined(_WIN32)
  out.hwnd = reinterpret_cast<void*>(id);
  return true;
#elif defined(__APPLE__)
  out.view = reinterpret_cast<::id>(id);
  return true;
#else
  switch (obs_get_nix_platform()) {
  case OBS_NIX_PLATFORM_X11_EGL:
    out.id = static_cast<std::uint32_t>(id);
    out.display = obs_get_nix_platform_display();
    return out.display != nullptr;
  case OBS_NIX_PLATFORM_WAYLAND:
    // Qt 6.9 made winId() the wl_surface; before that it is a plain number. The running Qt decides, not the headers.
    if (QLibraryInfo::version() >= QVersionNumber(6, 9)) {
      out.display = reinterpret_cast<void*>(id);
    } else if (QPlatformNativeInterface* native = QGuiApplication::platformNativeInterface()) {
      out.display = native->nativeResourceForWindow("surface", window);
    }
    return out.display != nullptr;
  default:
    return false;
  }
#endif
}

class SourceDisplay final : public QWidget {
public:
  SourceDisplay(QWidget* parent, obs_source_t* source, int maxFps)
      : QWidget(parent), source_(obs_source_get_weak_source(source)) {
    setProperty(kFpsProperty, clampDisplayFps(maxFps));
    timer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer_, &QTimer::timeout, this, [this] { step(); });
    timer_.setInterval(1000 / clampDisplayFps(maxFps));
  }

  ~SourceDisplay() override {
    stop();
    obs_weak_source_release(source_);
  }
  SourceDisplay(const SourceDisplay&) = delete;
  SourceDisplay& operator=(const SourceDisplay&) = delete;

  [[nodiscard]] QPaintEngine* paintEngine() const override { return native_ ? nullptr : QWidget::paintEngine(); }

protected:
  void showEvent(QShowEvent* event) override {
    QWidget::showEvent(event);
    timer_.start();
  }
  void hideEvent(QHideEvent* event) override {
    timer_.stop();
    stop();
    QWidget::hideEvent(event);
  }
  void paintEvent(QPaintEvent*) override {}
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    if (display_ != nullptr) {
      const QSize size = pixels();
      obs_display_resize(display_, static_cast<std::uint32_t>(size.width()), static_cast<std::uint32_t>(size.height()));
    }
  }
  bool event(QEvent* event) override {
    if (event->type() == QEvent::WinIdChange) {
      stop(); // the display belongs to the old window; the next step makes a new one
    } else if (event->type() == QEvent::DynamicPropertyChange) {
      if (static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == kTagProperty) {
        const QImage tag = property(kTagProperty).value<QImage>();
        const std::scoped_lock lock(tagMutex_);
        tag_ = tag;
        tagNew_ = true;
      } else {
        timer_.setInterval(1000 / clampDisplayFps(property(kFpsProperty).toInt()));
      }
    }
    return QWidget::event(event);
  }
  /// Qt destroys the native window when the widget moves to another top-level one (a dock that floats).
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::PlatformSurface &&
        static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
      stop();
    }
    return QWidget::eventFilter(watched, event);
  }

private:
  [[nodiscard]] QSize pixels() const {
    const QSizeF size = QSizeF(this->size()) * devicePixelRatioF();
    return {std::max(1, qRound(size.width())), std::max(1, qRound(size.height()))};
  }

  [[nodiscard]] bool canBeSeen() const { return isVisible() && !window()->isMinimized() && !visibleRegion().isEmpty(); }

  void step() {
    if (!canBeSeen()) {
      stop();
    } else if (display_ == nullptr) {
      start();
    } else {
      obs_display_set_enabled(display_, true); // one more frame
    }
  }

  void start() {
    makeNative();
    const WId id = winId();
    QWindow* handle = windowHandle();
    if (handle == nullptr || !handle->isExposed()) {
      return; // not on screen yet: the next step tries again
    }
    handle->removeEventFilter(this);
    handle->installEventFilter(this);
    const QSize size = pixels();
    gs_init_data info{};
    info.cx = static_cast<std::uint32_t>(size.width());
    info.cy = static_cast<std::uint32_t>(size.height());
    info.format = GS_BGRA;
    info.zsformat = GS_ZS_NONE;
    if (!setWindow(info.window, handle, id)) {
      return;
    }
    display_ = obs_display_create(&info, 0xFF000000);
    if (display_ != nullptr) {
      displayCounters.alive.fetch_add(1, std::memory_order_relaxed);
      obs_display_add_draw_callback(display_, &SourceDisplay::draw, this);
    }
  }

  /// The first time it is seen, when its place in the dock is final: the scroll area first, then this widget.
  void makeNative() {
    if (native_) {
      return;
    }
    // A native window is clipped by native parents only: without this it would be drawn over whatever the scroll area
    // has scrolled it under.
    for (QWidget* above = parentWidget(); above != nullptr && !above->isWindow(); above = above->parentWidget()) {
      auto* area = qobject_cast<QAbstractScrollArea*>(above->parentWidget());
      if (area != nullptr && area->viewport() == above && !above->testAttribute(Qt::WA_NativeWindow)) {
        above->setAttribute(Qt::WA_DontCreateNativeAncestors);
        above->setAttribute(Qt::WA_NativeWindow);
      }
    }
    native_ = true;
    setAttribute(Qt::WA_PaintOnScreen); // OBS paints, not Qt: the attributes of OBS's own displays
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
  }

  void stop() {
    if (display_ == nullptr) {
      return;
    }
    obs_display_remove_draw_callback(display_, &SourceDisplay::draw, this); // waits out a running one
    obs_display_destroy(display_);
    display_ = nullptr;
    displayCounters.alive.fetch_sub(1, std::memory_order_relaxed);
    if (tagTexture_ != nullptr) { // nothing draws it any more
      obs_enter_graphics();
      gs_texture_destroy(tagTexture_);
      obs_leave_graphics();
      tagTexture_ = nullptr;
    }
    const std::scoped_lock lock(tagMutex_);
    tagNew_ = true; // the next display makes its own
  }

  /// OBS graphics thread. A few hundred pixels, made once for each change; it never waits for the dock.
  void drawTag(std::uint32_t cx, std::uint32_t cy) {
    if (const std::unique_lock lock(tagMutex_, std::try_to_lock); lock.owns_lock() && tagNew_) {
      tagNew_ = false;
      gs_texture_destroy(tagTexture_);
      tagTexture_ = nullptr;
      if (!tag_.isNull()) {
        const std::uint8_t* bits = tag_.constBits();
        tagTexture_ = gs_texture_create(
            static_cast<std::uint32_t>(tag_.width()), static_cast<std::uint32_t>(tag_.height()), GS_BGRA, 1, &bits, 0);
        tagInset_ = static_cast<float>(kTagInset * tag_.devicePixelRatio());
      }
    }
    if (tagTexture_ == nullptr) {
      return;
    }
    gs_viewport_push();
    gs_projection_push();
    gs_matrix_push();
    gs_blend_state_push();
    gs_set_viewport(0, 0, static_cast<int>(cx), static_cast<int>(cy));
    gs_ortho(0.0F, static_cast<float>(cx), 0.0F, static_cast<float>(cy), -100.0F, 100.0F);
    gs_matrix_identity();
    gs_matrix_translate3f(tagInset_, tagInset_, 0.0F);
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA); // premultiplied
    gs_effect_t* effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
    gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), tagTexture_);
    while (gs_effect_loop(effect, "Draw")) {
      gs_draw_sprite(tagTexture_, 0, 0, 0);
    }
    gs_blend_state_pop();
    gs_matrix_pop();
    gs_projection_pop();
    gs_viewport_pop();
  }

  /// OBS graphics thread.
  static void draw(void* param, std::uint32_t cx, std::uint32_t cy) {
    auto* self = static_cast<SourceDisplay*>(param);
    if (obs_source_t* source = obs_weak_source_get_source(self->source_)) {
      const std::uint32_t w = obs_source_get_width(source);
      const std::uint32_t h = obs_source_get_height(source);
      const PixelRect where = fitInside(w, h, cx, cy);
      if (where.width > 0) {
        gs_viewport_push();
        gs_projection_push();
        gs_ortho(0.0F, static_cast<float>(w), 0.0F, static_cast<float>(h), -100.0F, 100.0F);
        gs_set_viewport(where.x, where.y, where.width, where.height);
        const bool previous = gs_set_linear_srgb(true); // as OBS's own previews do
        obs_source_video_render(source);
        gs_set_linear_srgb(previous);
        gs_projection_pop();
        gs_viewport_pop();
      }
      obs_source_release(source);
    }
    self->drawTag(cx, cy);
    displayCounters.drawn.fetch_add(1, std::memory_order_relaxed);
    obs_display_set_enabled(self->display_, false); // until the timer asks again
  }

  obs_weak_source_t* source_; ///< Weak: a thumbnail must not keep a removed source alive.
  obs_display_t* display_ = nullptr;
  bool native_ = false;
  std::mutex tagMutex_;
  QImage tag_;          // under tagMutex_, with tagNew_
  bool tagNew_ = false; // not a texture yet
  gs_texture_t* tagTexture_ = nullptr; // the graphics thread's while there is a display
  float tagInset_ = 0.0F;
  QTimer timer_;
};

} // namespace

QWidget* createSourceDisplay(QWidget* parent, const std::string& sourceUuid, int maxFps) {
  obs_source_t* source = obs_get_source_by_uuid(sourceUuid.c_str());
  if (source == nullptr) {
    return nullptr;
  }
  auto* display = new SourceDisplay(parent, source, maxFps);
  obs_source_release(source);
  return display;
}

} // namespace milkdobs::obs
