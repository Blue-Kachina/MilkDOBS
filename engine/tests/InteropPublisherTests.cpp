// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Zero-copy delivery (docs/09 Path W; docs/11 T24, T25): the picture against readback, every fallback, and who may touch
// a shared texture when. ObsSide does with plain D3D11 what libobs 31.1.1 does for GS_SHARED_KM_TEX textures.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "milkdobs/core/FrameMailbox.h"
#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/FramePublisher.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/InteropPublisher.h"

#include <d3d11.h> // after GlApi.h, which sets NOMINMAX
#include <dxgi.h>
#include <wrl/client.h>

using namespace milkdobs;
using namespace milkdobs::engine;
using Microsoft::WRL::ComPtr;

namespace {

struct Gl {
  std::unique_ptr<GlContext> root;
  std::unique_ptr<GlContext> context;
  std::string error;

  Gl() {
    root = GlContext::createRoot(error);
    if (root) {
      context = GlContext::createShared(*root, error);
    }
    if (context && !context->makeCurrent()) {
      error = "shared context could not be made current";
      context.reset();
    }
  }
  ~Gl() {
    if (context) {
      context->doneCurrent();
    }
  }
  Gl(const Gl&) = delete;
  Gl& operator=(const Gl&) = delete;
};

/// OBS's device and its keyed-mutex textures.
class ObsSide {
public:
  ObsSide(int width, int height, std::size_t count) : width_(width), height_(height) {
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &device_, nullptr, &context_))) {
      return;
    }
    target.adapterLuid = adapterLuidOf(device_.Get());
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS; // GS_RGBA
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    for (std::size_t i = 0; i < count; ++i) {
      Shared s;
      ComPtr<IDXGIResource> resource;
      HANDLE handle = nullptr;
      if (FAILED(device_->CreateTexture2D(&desc, nullptr, &s.texture)) || FAILED(s.texture.As(&s.mutex)) ||
          FAILED(s.texture.As(&resource)) || FAILED(resource->GetSharedHandle(&handle))) {
        return;
      }
      s.mutex->AcquireSync(0, INFINITE); // libobs does this at creation; the adapter lets go again
      s.mutex->ReleaseSync(0);
      shared_.push_back(s);
      target.sharedHandles.push_back(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(handle)));
    }
    desc.MiscFlags = 0;
    if (FAILED(device_->CreateTexture2D(&desc, nullptr, &picture_))) {
      return;
    }
    desc.BindFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ok = SUCCEEDED(device_->CreateTexture2D(&desc, nullptr, &staging_));
  }

  /// What video_render does: lock with no wait, copy, unlock. False: somebody holds the mutex.
  bool take(int slot) {
    const Shared& s = shared_[static_cast<std::size_t>(slot)];
    if (s.mutex->AcquireSync(0, 0) != S_OK) {
      return false;
    }
    context_->CopyResource(picture_.Get(), s.texture.Get());
    return s.mutex->ReleaseSync(0) == S_OK;
  }
  bool lock(int slot) { return shared_[static_cast<std::size_t>(slot)].mutex->AcquireSync(0, 0) == S_OK; }
  void unlock(int slot) { shared_[static_cast<std::size_t>(slot)].mutex->ReleaseSync(0); }

  /// The picture OBS would draw: RGBA8, top row first.
  std::vector<std::uint8_t> pixels() {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4);
    context_->CopyResource(staging_.Get(), picture_.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
      return {};
    }
    const auto row = static_cast<std::size_t>(width_) * 4;
    for (std::size_t y = 0; y < static_cast<std::size_t>(height_); ++y) {
      std::memcpy(out.data() + y * row, static_cast<const std::uint8_t*>(mapped.pData) + y * mapped.RowPitch, row);
    }
    context_->Unmap(staging_.Get(), 0);
    return out;
  }

  bool ok = false;
  InteropTarget target;

private:
  struct Shared {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<IDXGIKeyedMutex> mutex;
  };
  int width_;
  int height_;
  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> context_;
  std::vector<Shared> shared_;
  ComPtr<ID3D11Texture2D> picture_;
  ComPtr<ID3D11Texture2D> staging_;
};

/// Rows in the other order: readback delivers the bottom row first, and OBS flips it while uploading.
std::vector<std::uint8_t> flipped(const std::vector<std::uint8_t>& rgba, int width) {
  const std::size_t row = static_cast<std::size_t>(width) * 4;
  std::vector<std::uint8_t> out(rgba.size());
  for (std::size_t at = 0; at + row <= rgba.size(); at += row) {
    std::memcpy(out.data() + (rgba.size() - row - at), rgba.data() + at, row);
  }
  return out;
}

/// A picture with no symmetry: every channel, alpha included, differs from pixel to pixel. Bottom row first.
std::vector<std::uint8_t> pattern(int width, int height) {
  std::vector<std::uint8_t> out;
  out.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
  std::uint32_t state = 12345;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      state = state * 1664525U + 1013904223U;
      out.push_back(static_cast<std::uint8_t>(x * 255 / std::max(width - 1, 1)));
      out.push_back(static_cast<std::uint8_t>(y * 255 / std::max(height - 1, 1)));
      out.push_back(static_cast<std::uint8_t>(state >> 24));
      out.push_back(static_cast<std::uint8_t>(state >> 16));
    }
  }
  return out;
}

/// "" if equal; otherwise what differs. Do not CHECK two pictures with ==: Catch2 3.9.1 crashes while it prints them (an
/// access violation in its reporter, seen with no GL involved, when the text holds arbitrary bytes).
std::string difference(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
  if (a.size() != b.size()) {
    return "sizes " + std::to_string(a.size()) + " and " + std::to_string(b.size());
  }
  std::size_t count = 0;
  std::size_t first = 0;
  int most[4] = {};
  for (std::size_t i = 0; i < a.size(); ++i) {
    const int d = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
    first = d != 0 && count == 0 ? i : first;
    count += d != 0 ? 1U : 0U;
    most[i % 4] = std::max(most[i % 4], d);
  }
  if (count == 0) {
    return {};
  }
  return std::to_string(count) + " of " + std::to_string(a.size()) + " bytes, first at " + std::to_string(first) +
         ", largest difference r " + std::to_string(most[0]) + " g " + std::to_string(most[1]) + " b " +
         std::to_string(most[2]) + " a " + std::to_string(most[3]);
}

void upload(const FrameTarget& target, const std::vector<std::uint8_t>& rgba) {
  glBindTexture(GL_TEXTURE_2D, target.texture());
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, target.width(), target.height(), GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
}

/// One frame of a single colour made from its number, submitted without polling.
void submitColour(const GlApi& gl, FramePublisher& publisher, std::uint64_t number) {
  publisher.beginFrame();
  gl.bindFramebuffer(glc::kFramebuffer, publisher.target().framebuffer());
  glClearColor(static_cast<float>(number % 256) / 255.0F, static_cast<float>(number / 256 % 256) / 255.0F, 0.0F, 1.0F);
  glClear(GL_COLOR_BUFFER_BIT);
  gl.bindFramebuffer(glc::kFramebuffer, 0);
  publisher.submit(number, static_cast<std::int64_t>(number));
}

std::uint64_t numberIn(const std::uint8_t* pixel) { return pixel[0] + 256ULL * pixel[1]; }

std::string envValue(const char* name) {
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return {};
  }
  std::string out(value);
  std::free(value);
  return out;
}

bool waitFor(const std::function<bool()>& done, int ms = 20000) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (!done()) {
    if (std::chrono::steady_clock::now() > end) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return true;
}

} // namespace

// Skips only where the machine cannot do interop at all; every other failure is a test failure.
#define REQUIRE_INTEROP(gl, obs)                                                                                         \
  if (!(gl).context) {                                                                                                   \
    SKIP("no GL 3.3 context on this machine: " << (gl).error);                                                           \
  }                                                                                                                      \
  if (wglGetProcAddress("wglDXOpenDeviceNV") == nullptr) {                                                               \
    SKIP("no WGL_NV_DX_interop2 on this machine: " << (gl).context->renderer());                                         \
  }                                                                                                                      \
  REQUIRE((obs).ok)

TEST_CASE("Path W shows exactly the picture of Path R, the right way up (T24, T25)", "[engine][gpu][interop]") {
  constexpr int kWidth = 322; // no multiple of 4 pixels: a wrong row pitch would show
  constexpr int kHeight = 181;
  Gl gl;
  ObsSide obs(kWidth, kHeight, core::FrameMailbox::slotCountFor(0));
  REQUIRE_INTEROP(gl, obs);
  const GlApi& api = gl.context->api();
  const std::vector<std::uint8_t> source = pattern(kWidth, kHeight);

  core::FrameMailbox readMailbox;
  core::FrameMailbox sharedMailbox;
  FramePublisher readback(api, readMailbox, kWidth, kHeight);
  FramePublisher shared(api, sharedMailbox, kWidth, kHeight);
  std::string reason;
  auto interop = InteropPublisher::create(api, obs.target, kWidth, kHeight, reason);
  INFO(reason);
  REQUIRE(interop);
  shared.useInterop(std::move(interop));
  for (FramePublisher* publisher : {&readback, &shared}) {
    publisher->beginFrame();
    upload(publisher->target(), source);
    publisher->submit(7, 70);
    REQUIRE(publisher->waitForNewest(5'000'000'000ULL));
  }
  const auto a = readMailbox.acquire();
  const auto b = sharedMailbox.acquire();
  REQUIRE(a.frame != nullptr);
  REQUIRE(b.frame != nullptr);
  CHECK(a.frame->sharedSlot == -1);
  REQUIRE(b.frame->sharedSlot >= 0);
  CHECK(b.frame->number == 7);
  CHECK(b.frame->videoTimeNs == 70);
  CHECK(b.frame->width == kWidth);
  CHECK(b.frame->height == kHeight);
  REQUIRE(obs.take(b.frame->sharedSlot));
  const auto drawn = obs.pixels();
  CHECK(difference(drawn, flipped(a.frame->rgba, kWidth)) == "");
  CHECK(difference(drawn, flipped(source, kWidth)) == "");
  CHECK(difference(drawn, source) != ""); // the pattern would show a missing flip
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("Interop falls back with a reason: extension, adapter, registration, handles (T24)", "[engine][gpu][interop]") {
  Gl gl;
  ObsSide obs(64, 32, core::FrameMailbox::slotCountFor(0));
  REQUIRE_INTEROP(gl, obs);
  const auto reasonFor = [&](const InteropTarget& target, int width = 64) {
    std::string reason;
    CHECK(InteropPublisher::create(gl.context->api(), target, width, 32, reason) == nullptr);
    return reason;
  };
  InteropTarget target = obs.target;
  target.forced = InteropFault::NoExtension;
  CHECK(reasonFor(target).find("WGL_NV_DX_interop2") != std::string::npos);
  target.forced = InteropFault::AdapterMismatch;
  CHECK(reasonFor(target).find("different graphics adapters") != std::string::npos);
  target.forced = InteropFault::Registration;
  CHECK(reasonFor(target).find("wglDXRegisterObjectNV") != std::string::npos);

  // Not forced: the real errors.
  target = obs.target;
  target.adapterLuid ^= 0x5A5A5A5A;
  CHECK(reasonFor(target).find("adapter") != std::string::npos);
  target = obs.target;
  target.sharedHandles[1] = 0xDEAD0001U;
  CHECK(reasonFor(target).find("could not be opened") != std::string::npos);
  CHECK(reasonFor(obs.target, 65).find("another size") != std::string::npos);

  std::string reason; // and after all that it still works
  CHECK(InteropPublisher::create(gl.context->api(), obs.target, 64, 32, reason) != nullptr);
  CHECK(reason.empty());
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("Interop that fails while running continues as readback (T24)", "[engine][gpu][interop]") {
  Gl gl;
  ObsSide obs(64, 32, core::FrameMailbox::slotCountFor(0));
  REQUIRE_INTEROP(gl, obs);
  core::FrameMailbox mailbox;
  FramePublisher publisher(gl.context->api(), mailbox, 64, 32);
  obs.target.forced = InteropFault::Publish;
  obs.target.publishFaultAfter = 3;
  std::string reason;
  publisher.useInterop(InteropPublisher::create(gl.context->api(), obs.target, 64, 32, reason));
  REQUIRE(publisher.shared());
  int sharedFrames = 0;
  int readFrames = 0;
  std::uint64_t last = 0;
  for (std::uint64_t n = 1; n <= 12; ++n) {
    submitColour(gl.context->api(), publisher, n);
    glFinish();
    (void)publisher.poll(0, true); // as a rendering deck: this frame goes out in the next iteration
    const auto got = mailbox.acquire();
    if (!got.fresh) {
      continue;
    }
    CHECK(got.frame->number > last);
    last = got.frame->number;
    if (got.frame->sharedSlot >= 0) {
      CHECK(readFrames == 0); // it never goes back by itself
      ++sharedFrames;
    } else {
      ++readFrames;
      REQUIRE(got.frame->rgba.size() == 64U * 32U * 4U);
      CHECK(numberIn(got.frame->rgba.data()) == got.frame->number);
    }
  }
  CHECK(sharedFrames == 3);
  CHECK(readFrames == 6); // of 12: one is always held back, and the two in flight at the failure are lost
  CHECK_FALSE(publisher.shared());
  CHECK(publisher.interopFailure() == "forced publish failure");
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("A locked shared texture drops frames without waiting, then falls back", "[engine][gpu][interop]") {
  Gl gl;
  ObsSide obs(64, 32, core::FrameMailbox::slotCountFor(0));
  REQUIRE_INTEROP(gl, obs);
  core::FrameMailbox mailbox;
  FramePublisher publisher(gl.context->api(), mailbox, 64, 32);
  std::string reason;
  publisher.useInterop(InteropPublisher::create(gl.context->api(), obs.target, 64, 32, reason));
  REQUIRE(publisher.shared());
  std::uint64_t n = 0;
  const auto step = [&] {
    submitColour(gl.context->api(), publisher, ++n);
    glFinish();
    const auto start = std::chrono::steady_clock::now();
    const int published = publisher.poll(0);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(100));
    return published;
  };
  CHECK(step() == 1);
  for (int slot = 0; slot < 3; ++slot) {
    REQUIRE(obs.lock(slot));
  }
  CHECK(step() == 0);
  CHECK(publisher.sharedBusy() == 1);
  CHECK(publisher.shared()); // one busy frame is no reason to give up
  for (int slot = 0; slot < 3; ++slot) {
    obs.unlock(slot);
  }
  CHECK(step() == 1);
  for (int slot = 0; slot < 3; ++slot) {
    REQUIRE(obs.lock(slot));
  }
  for (int i = 0; i < FramePublisher::kMaxBusyInARow; ++i) {
    CHECK(step() == 0);
  }
  CHECK_FALSE(publisher.shared());
  CHECK(publisher.interopFailure().find("locked") != std::string::npos);
  CHECK(step() == 1);
  const auto got = mailbox.acquire();
  REQUIRE(got.frame != nullptr);
  CHECK(got.frame->sharedSlot == -1);
  CHECK(got.frame->number == n);
}

TEST_CASE("Two threads on the shared textures: no torn or wrong picture, no busy mutex", "[engine][gpu][interop][race]") {
  constexpr int kSize = 512;
  for (const int slack : {0, 1, 2}) {
    CAPTURE(slack);
    Gl gl;
    ObsSide obs(kSize, kSize, core::FrameMailbox::slotCountFor(slack));
    REQUIRE_INTEROP(gl, obs);
    core::FrameMailbox mailbox(slack);
    FramePublisher publisher(gl.context->api(), mailbox, kSize, kSize);
    std::string reason;
    publisher.useInterop(InteropPublisher::create(gl.context->api(), obs.target, kSize, kSize, reason));
    INFO(reason);
    REQUIRE(publisher.shared());

    std::atomic<bool> stop{false};
    std::uint64_t taken = 0;
    std::uint64_t busy = 0;
    std::uint64_t wrong = 0;
    std::uint64_t backwards = 0;
    std::thread reader([&] { // OBS's graphics thread, as fast as it can
      std::uint64_t last = 0;
      while (!stop.load(std::memory_order_acquire)) {
        const auto got = mailbox.acquire();
        if (!got.fresh) {
          std::this_thread::yield();
          continue;
        }
        backwards += got.frame->number <= last ? 1U : 0U;
        last = got.frame->number;
        if (got.frame->sharedSlot < 0 || !obs.take(got.frame->sharedSlot)) {
          ++busy;
          continue;
        }
        ++taken;
        const auto pixels = obs.pixels();
        bool same = pixels.size() == static_cast<std::size_t>(kSize) * kSize * 4;
        for (std::size_t i = 0; same && i < pixels.size(); i += 4) {
          same = numberIn(&pixels[i]) == got.frame->number;
        }
        wrong += same ? 0U : 1U;
      }
    });
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    std::uint64_t n = 0;
    while (std::chrono::steady_clock::now() < end && n < 60000) {
      submitColour(gl.context->api(), publisher, ++n);
      (void)publisher.poll(200'000, true);
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    INFO("submitted " << n << ", taken " << taken);
    CHECK(taken > 50);
    CHECK(busy == 0);
    CHECK(wrong == 0);
    CHECK(backwards == 0);
    CHECK(publisher.sharedBusy() == 0);
    CHECK(publisher.shared());
    CHECK(glGetError() == GL_NO_ERROR);
  }
}

namespace {

constexpr std::int64_t kInterval = 16'666'667;

// A still picture with no symmetry, from the preset's own shaders: the same in every run (the picture of T25,
// obs/tests/host/presets/colour). A classic preset with one coloured shape was not: about 1 % of its bytes differed between
// two readback runs.
constexpr const char* kQuadrants =
    "MILKDROP_PRESET_VERSION=201\nPSVERSION=2\nPSVERSION_WARP=2\nPSVERSION_COMP=2\n[preset00]\nfGammaAdj=1.0\nfDecay=1.0\n"
    "fVideoEchoAlpha=0.0\nfWaveAlpha=0.0\nwarp_1=`shader_body\nwarp_2=`{\nwarp_3=`    ret = float3(0.5, 0.5, 0.5);\nwarp_4=`}\n"
    "comp_1=`shader_body\ncomp_2=`{\ncomp_3=`    float x = uv.x;\ncomp_4=`    float y = uv.y;\n"
    "comp_5=`    ret = float3(x < 0.5 ? 0.9 : 0.1, y < 0.5 ? 0.7 : 0.2, (x < 0.25 && y < 0.25) ? 0.8 : 0.1);\n"
    "comp_6=`    if (y > 0.4 && y < 0.6) ret = floor(x * 8.0).xxx / 7.0;\ncomp_7=`}\n";

struct DeckRun {
  std::vector<std::uint8_t> picture; // top row first
  bool sharedAtStart = false;
  bool sharedAtEnd = false;
  std::string failure;
  std::uint64_t published = 0;
};

/// Shows kQuadrants on a deck for `frames` ticks and returns the last picture as OBS would draw it.
DeckRun showQuadrants(const std::shared_ptr<const ProjectMLibrary>& library, const GlContext& root, ObsSide* obs, int frames,
                     const std::string& readbackAfterHalf = {}) {
  DeckRun run;
  Deck::Config config;
  config.width = 320;
  config.height = 180;
  if (obs != nullptr) {
    config.interop = obs->target;
  }
  Deck deck(library, root, config);
  std::string error;
  REQUIRE(deck.start(error)); // an interop failure is not a start failure
  run.sharedAtStart = deck.deliversShared();
  deck.requestLoad(std::make_shared<const std::string>(kQuadrants), 1, true);
  REQUIRE(waitFor([&] { return deck.completedToken() == 1; }));
  REQUIRE(deck.state() == DeckState::Ready);
  deck.setRendering(true);
  for (int i = 1; i <= frames; ++i) {
    if (i == frames / 2 && !readbackAfterHalf.empty()) {
      deck.requestReadback(readbackAfterHalf);
    }
    const std::uint64_t before = deck.framesRendered() + deck.gpuThrottledTicks();
    deck.tick(i * kInterval, kInterval);
    REQUIRE(waitFor([&] { return deck.framesRendered() + deck.gpuThrottledTicks() > before; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  const auto got = deck.mailbox().acquire();
  REQUIRE(got.frame != nullptr);
  if (got.frame->sharedSlot >= 0) {
    REQUIRE(obs != nullptr);
    REQUIRE(obs->take(got.frame->sharedSlot));
    run.picture = obs->pixels();
  } else {
    run.picture = flipped(got.frame->rgba, config.width);
  }
  run.sharedAtEnd = deck.deliversShared();
  run.failure = deck.interopFailure();
  run.published = deck.mailbox().publishedCount();
  deck.stop();
  return run;
}

} // namespace

TEST_CASE("A deck shows the same picture through Path W, Path R and every fallback (T24, T25)",
          "[engine][gpu][deck][interop]") {
  const std::string dll = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (dll.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  Gl gl;
  ObsSide obs(320, 180, core::FrameMailbox::slotCountFor(0));
  REQUIRE_INTEROP(gl, obs);
  auto loaded = ProjectMLibrary::load(dll);
  INFO(loaded.unavailableReason);
  REQUIRE(loaded.library);
  const std::shared_ptr<const ProjectMLibrary> library = std::move(loaded.library);
  const GlContext& root = *gl.root;

  const DeckRun readback = showQuadrants(library, root, nullptr, 20);
  CHECK_FALSE(readback.sharedAtStart);
  CHECK(readback.failure.empty()); // readback by choice is not a fallback
  CHECK(difference(readback.picture, flipped(readback.picture, 320)) != "");

  const DeckRun shared = showQuadrants(library, root, &obs, 20);
  CHECK(shared.sharedAtStart);
  CHECK(shared.sharedAtEnd);
  CHECK(shared.failure.empty());
  CHECK(difference(shared.picture, readback.picture) == "");

  for (const InteropFault fault : {InteropFault::NoExtension, InteropFault::AdapterMismatch, InteropFault::Registration}) {
    CAPTURE(static_cast<int>(fault));
    obs.target.forced = fault;
    const DeckRun run = showQuadrants(library, root, &obs, 20);
    CHECK_FALSE(run.sharedAtStart);
    CHECK_FALSE(run.failure.empty());
    CHECK(difference(run.picture, readback.picture) == "");
  }
  obs.target.forced = InteropFault::Publish;
  obs.target.publishFaultAfter = 8;
  const DeckRun midway = showQuadrants(library, root, &obs, 20);
  CHECK(midway.sharedAtStart);
  CHECK_FALSE(midway.sharedAtEnd);
  CHECK_FALSE(midway.failure.empty());
  CHECK(difference(midway.picture, readback.picture) == "");

  obs.target.forced = InteropFault::None;
  const DeckRun asked = showQuadrants(library, root, &obs, 20, "the reader gave up");
  CHECK(asked.sharedAtStart);
  CHECK_FALSE(asked.sharedAtEnd);
  CHECK(asked.failure == "the reader gave up");
  CHECK(difference(asked.picture, readback.picture) == "");
}
