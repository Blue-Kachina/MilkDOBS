// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/engine/Deck.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include "Platform.h"
#include "milkdobs/core/MilkdawpPreset.h"
#include "milkdobs/core/PresetClock.h"
#include "milkdobs/core/SubjectMatte.h"
#include "milkdobs/engine/FramePublisher.h"

namespace milkdobs::engine {

namespace {
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void onPresetFailed(const char*, const char* message, void* userData) {
  auto* text = static_cast<std::string*>(userData);
  *text = message != nullptr ? message : "preset failed";
}

char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool sameText(std::string_view a, std::string_view b) noexcept {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

bool isSubjectName(std::string_view name) noexcept { return sameText(name, "subject"); }
bool isInputName(std::string_view name) noexcept {
  return sameText(name, "camera") || sameText(name, "video") || isSubjectName(name);
}

void onTextureLoad(const char* name, ProjectMTextureLoadData* data, void* userData) {
  const unsigned int texture = *static_cast<const unsigned int*>(userData);
  if (texture != 0 && name != nullptr && isInputName(name)) {
    data->textureId = texture;
    data->width = kInputTextureSize;
    data->height = kInputTextureSize;
    data->channels = 4;
  }
}

/// Whether the preset has a sampler whose name (without `sampler_` and a wrap/filter prefix) `wanted` accepts.
bool namesSampler(std::string_view text, bool (*wanted)(std::string_view) noexcept) noexcept {
  constexpr std::string_view kSampler = "sampler_";
  const auto inName = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
  };
  while (!text.empty()) {
    const std::size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    line = line.substr(0, line.find("//")); // each line of a shader is one line of the preset
    for (std::size_t at = 0; at + kSampler.size() < line.size(); ++at) {
      if (!sameText(line.substr(at, kSampler.size()), kSampler) || (at > 0 && inName(line[at - 1]))) {
        continue;
      }
      std::string_view name = line.substr(at + kSampler.size());
      std::size_t length = 0;
      while (length < name.size() && inName(name[length])) {
        ++length;
      }
      name = name.substr(0, length);
      if (name.size() > 3 && name[2] == '_') {
        name.remove_prefix(3); // fc_, pw_, ...: projectM drops any two letters here
      }
      if (wanted(name)) {
        return true;
      }
    }
  }
  return false;
}
} // namespace

bool samplesInputTexture(std::string_view text) noexcept { return namesSampler(text, &isInputName); }
bool samplesSubject(std::string_view text) noexcept { return namesSampler(text, &isSubjectName); }

// Everything that only the deck thread touches.
struct Deck::ThreadState {
  std::unique_ptr<GlContext> context;
  std::unique_ptr<FramePublisher> publisher;
  std::unique_ptr<ProjectMInstance> instance;
  std::unique_ptr<FrameTarget> snapshotTarget; // made at start-up, so a request on the visible deck allocates nothing
  std::string failure; // set by projectM's preset-switch-failed callback, on this thread
  std::vector<float> pcm = std::vector<float>(4096 * 2);
  std::uint64_t frameNumber = 0;
  core::PresetClock clock;
  unsigned int inputTexture = 0; // made when a preset first samples it; projectM reads it but never owns it
  std::unique_ptr<core::SubjectMatte> matte; // made with subjectPicture, when a preset first samples the subject
  std::vector<std::uint8_t> subjectPicture;  // the picture with the subject as its alpha
  bool wantsSubject = false;                 // the loaded preset samples it
  std::int64_t lastV = -1; // video time of the last frame, warm-up frames included
};

Deck::Deck(std::shared_ptr<const ProjectMLibrary> library, const GlContext& root, Config config)
    : library_(std::move(library)), root_(root), config_(std::move(config)), mailbox_(config_.deliverySlackFrames),
      traces_(config_.traceCapacity) {}

Deck::~Deck() { stop(); }

bool Deck::start(std::string& error) {
  thread_ = std::thread([this] { threadMain(); });
  startState_.wait(0);
  if (startState_.load() != 1) {
    error = startError_;
    if (thread_.joinable()) {
      thread_.join();
    }
    return false;
  }
  return true;
}

void Deck::stop() {
  if (!thread_.joinable()) {
    return;
  }
  stopping_.store(true, std::memory_order_release);
  wake();
  thread_.join();
}

void Deck::setThreadPriority(int priority) noexcept {
  if (thread_.joinable()) {
    engine::setThreadPriority(thread_, priority);
  }
}

void Deck::wake() noexcept {
  wakeSeq_.fetch_add(1, std::memory_order_release);
  wakeSeq_.notify_one();
}

void Deck::tick(std::int64_t videoTimeNs, std::int64_t frameIntervalNs) noexcept {
  latestV_.store(videoTimeNs, std::memory_order_relaxed);
  intervalNs_.store(frameIntervalNs, std::memory_order_relaxed);
  tickCount_.fetch_add(1, std::memory_order_release);
  wake();
}

void Deck::setRendering(bool rendering) noexcept {
  oneFrame_.store(false, std::memory_order_relaxed); // a preview nobody got to: not after the take
  rendering_.store(rendering, std::memory_order_release);
  wake();
}

void Deck::requestLoad(std::shared_ptr<const std::string> presetText, std::uint64_t token, bool hardCut) {
  {
    const std::lock_guard lock(commandMutex_);
    commands_.push_back(Command{std::move(presetText), token, hardCut});
    haveCommands_.store(true, std::memory_order_release);
  }
  state_.store(DeckState::Preparing, std::memory_order_release);
  wake();
}

void Deck::requestSnapshot() noexcept {
  snapshotPending_.store(true, std::memory_order_release);
  wake();
}

Snapshot Deck::snapshot() const {
  const std::lock_guard lock(commandMutex_);
  return snapshot_;
}

void Deck::requestBurn(const Snapshot& snapshot) {
  {
    const std::lock_guard lock(commandMutex_);
    burnRequest_ = snapshot;
  }
  burnPending_.store(true, std::memory_order_release);
  wake();
}

std::string Deck::interopFailure() const {
  const std::lock_guard lock(commandMutex_);
  return interopFailure_;
}

void Deck::requestReadback(const std::string& reason) {
  {
    const std::lock_guard lock(commandMutex_);
    readbackReason_ = reason;
  }
  readbackPending_.store(true, std::memory_order_release);
  wake();
}

void Deck::updateDelivery() {
  FramePublisher& publisher = *ts_->publisher;
  if (readbackPending_.exchange(false, std::memory_order_acq_rel)) {
    std::string reason;
    {
      const std::lock_guard lock(commandMutex_);
      reason = readbackReason_;
    }
    publisher.abandonInterop(reason);
  }
  if (deliversShared_.load(std::memory_order_relaxed) && !publisher.shared()) {
    {
      const std::lock_guard lock(commandMutex_);
      interopFailure_ = publisher.interopFailure();
    }
    deliversShared_.store(false, std::memory_order_release); // after the reason: a reader that sees this finds it
  }
}

std::vector<LoadRecord> Deck::loadRecords() const {
  const std::lock_guard lock(commandMutex_);
  return loads_;
}

LoadRecord Deck::lastLoad() const {
  const std::lock_guard lock(commandMutex_);
  return loads_.empty() ? LoadRecord{} : loads_.back();
}

void Deck::threadMain() {
  ThreadState state;
  ts_ = &state;
  if (config_.threadPriority != 0) {
    setCurrentThreadPriority(config_.threadPriority);
  }

  std::string error;
  state.context = GlContext::createShared(root_, error);
  if (state.context && !state.context->makeCurrent()) {
    error = "deck context could not be made current";
    state.context.reset();
  }
  if (state.context) {
    state.publisher = std::make_unique<FramePublisher>(state.context->api(), mailbox_, config_.width, config_.height,
                                                       config_.gpuTimestamps);
    if (!state.publisher->valid()) {
      error = "deck render target is incomplete";
      state.publisher.reset();
    }
  }
  if (state.publisher) {
    ProjectMInstance::Settings settings;
    settings.width = config_.width;
    settings.height = config_.height;
    settings.fps = config_.fps;
    settings.meshWidth = config_.meshWidth;
    settings.meshHeight = config_.meshHeight;
    settings.textureSearchPaths = config_.textureSearchPaths;
    state.instance = ProjectMInstance::create(library_, settings, error);
    if (state.instance) {
      state.instance->setPresetSwitchFailedCallback(&onPresetFailed, &state.failure);
      state.instance->setTextureLoadCallback(&onTextureLoad, &state.inputTexture);
    }
  }
  if (state.instance) {
    state.snapshotTarget = std::make_unique<FrameTarget>(state.context->api(), config_.width, config_.height);
  }
  if (state.instance && config_.interop) {
    std::string reason;
    auto interop = InteropPublisher::create(state.context->api(), *config_.interop, config_.width, config_.height, reason);
    if (interop) {
      state.publisher->useInterop(std::move(interop));
      deliversShared_.store(true, std::memory_order_release);
    } else {
      const std::lock_guard lock(commandMutex_);
      interopFailure_ = reason;
    }
  }
  if (!state.instance) {
    startError_ = error.empty() ? "deck start failed" : error;
    startState_.store(2);
    startState_.notify_all();
    state.publisher.reset();
    state.context.reset();
    ts_ = nullptr;
    return;
  }
  startState_.store(1);
  startState_.notify_all();

  std::uint64_t lastRenderedTick = 0;
  for (;;) {
    const std::uint32_t seq = wakeSeq_.load(std::memory_order_acquire);
    if (stopping_.load(std::memory_order_acquire)) {
      break;
    }
    updateDelivery();
    // Loads run here, on this deck's own thread: LIVE is unaffected when this is the CUE deck.
    while (haveCommands_.load(std::memory_order_acquire)) {
      Command command;
      {
        const std::lock_guard lock(commandMutex_);
        if (commands_.empty()) {
          haveCommands_.store(false, std::memory_order_relaxed);
          break;
        }
        command = std::move(commands_.front());
        commands_.pop_front();
      }
      executeLoad(command);
    }
    const std::uint64_t tickNow = tickCount_.load(std::memory_order_acquire);
    if (rendering_.load(std::memory_order_acquire) && tickNow != lastRenderedTick) {
      const auto skipped = static_cast<std::uint32_t>(lastRenderedTick == 0 ? 0 : tickNow - lastRenderedTick - 1);
      skipped_.fetch_add(skipped, std::memory_order_relaxed);
      lastRenderedTick = tickNow;
      // Frames are normally published at the end of renderFrame. hasRoom() polls only at the in-flight limit. OBS has
      // read the mailbox by then (it reads before it wakes the decks, D24), so publishing here cannot race with it.
      if (!state.publisher->hasRoom(config_.maxFramesInFlight)) {
        // The GPU really has not finished our last frames: skip this tick instead of queuing more work behind them.
        throttled_.fetch_add(1, std::memory_order_relaxed);
      } else {
        renderFrame(latestV_.load(std::memory_order_relaxed), true, skipped);
      }
    } else if (tickNow != lastRenderedTick && state_.load(std::memory_order_acquire) == DeckState::Ready &&
               oneFrame_.exchange(false, std::memory_order_acq_rel)) {
      lastRenderedTick = tickNow; // a preview of a parked deck: its frame times and gaps are not LIVE's, so no trace
      renderFrame(latestV_.load(std::memory_order_relaxed), false, 0);
    } else {
      state.publisher->poll(); // a parked deck still publishes its last warmed-up frame
      (void)state.publisher->takeSlowestRetired(); // nobody sees a parked deck's frames
    }
    updateDelivery();
    wakeSeq_.wait(seq);
  }

  // Destroy GL objects on the thread that owns them, with the context current.
  {
    const std::lock_guard lock(commandMutex_);
    if (snapshot_.ready != nullptr) {
      state.context->api().deleteSync(snapshot_.ready);
    }
    snapshot_ = {};
  }
  state.snapshotTarget.reset();
  state.instance.reset();
  if (state.inputTexture != 0) {
    glDeleteTextures(1, &state.inputTexture); // after the instance that samples it
  }
  state.publisher.reset();
  state.context->doneCurrent();
  state.context.reset();
  ts_ = nullptr;
}

void Deck::takeSnapshot() {
  // One GPU copy of the frame just rendered. The visible deck never waits: the reader waits for the fence, on the GPU.
  auto& s = *ts_;
  const GlApi& gl = s.context->api();
  if (s.snapshotTarget && s.snapshotTarget->valid()) {
    const FrameTarget& from = s.publisher->target();
    gl.bindFramebuffer(glc::kReadFramebuffer, from.framebuffer());
    gl.bindFramebuffer(glc::kDrawFramebuffer, s.snapshotTarget->framebuffer());
    gl.blitFramebuffer(0, 0, from.width(), from.height(), 0, 0, from.width(), from.height(), GL_COLOR_BUFFER_BIT,
                       GL_NEAREST);
    gl.bindFramebuffer(glc::kReadFramebuffer, 0);
    gl.bindFramebuffer(glc::kDrawFramebuffer, 0);
    const GLsync_ ready = gl.fenceSync(glc::kSyncGpuCommandsComplete, 0);
    glFlush(); // another context can only wait for a fence that has reached the GPU
    const std::lock_guard lock(commandMutex_);
    if (snapshot_.ready != nullptr) {
      gl.deleteSync(snapshot_.ready);
    }
    snapshot_ = Snapshot{s.snapshotTarget->texture(), ready};
  }
  snapshotSerial_.fetch_add(1, std::memory_order_release);
}

void Deck::burnIfRequested() {
  if (!burnPending_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  Snapshot source;
  {
    const std::lock_guard lock(commandMutex_);
    source = burnRequest_;
    burnRequest_ = {};
  }
  if (source.texture != 0 && source.ready != nullptr) {
    ts_->context->api().waitSync(source.ready, 0, ~0ULL); // GL_TIMEOUT_IGNORED: a GPU-side wait
    ts_->instance->burnTexture(source.texture);
  }
  burnsDone_.fetch_add(1, std::memory_order_release);
}

/// Before a preset loads: gives projectM a texture to find, black, if the preset samples one.
void Deck::prepareInput(bool sampled, bool subject) {
  auto& s = *ts_;
  s.wantsSubject = subject;
  if (subject && !s.matte) {
    s.matte = std::make_unique<core::SubjectMatte>();
    s.subjectPicture.resize(static_cast<std::size_t>(kInputTextureSize) * kInputTextureSize * 4);
  } else if (subject) {
    s.matte->reset();
  }
  if (!sampled || samplesInput_.load(std::memory_order_relaxed)) {
    samplesInput_.store(sampled, std::memory_order_release);
    return;
  }
  constexpr std::size_t kBytes = static_cast<std::size_t>(kInputTextureSize) * kInputTextureSize * 4;
  if (s.inputTexture == 0) {
    glGenTextures(1, &s.inputTexture);
    glBindTexture(GL_TEXTURE_2D, s.inputTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); // no mipmaps: complete without them
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // No writer touches the mailbox before samplesInput() is first true, so this thread may give every slot its memory:
    // the graphics thread then never allocates.
    for (int i = 0; i < 3; ++i) {
      input_.beginWrite().rgba.resize(kBytes);
      input_.commit();
      (void)input_.acquire();
    }
  } else {
    glBindTexture(GL_TEXTURE_2D, s.inputTexture);
    (void)input_.acquire(); // a picture from when an earlier preset sampled it
  }
  const std::vector<std::uint8_t> black(kBytes, 0);
  glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(glc::kRgba8), kInputTextureSize, kInputTextureSize, 0, GL_RGBA,
               GL_UNSIGNED_BYTE, black.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  samplesInput_.store(true, std::memory_order_release);
}

void Deck::uploadInput() {
  if (!samplesInput_.load(std::memory_order_relaxed)) {
    return;
  }
  const auto picture = input_.acquire();
  if (!picture.fresh || picture.frame->width != kInputTextureSize || picture.frame->height != kInputTextureSize) {
    return;
  }
  const std::uint8_t* pixels = picture.frame->rgba.data();
  if (ts_->wantsSubject && picture.frame->rgba.size() == ts_->subjectPicture.size()) {
    std::copy(picture.frame->rgba.begin(), picture.frame->rgba.end(), ts_->subjectPicture.begin());
    if (inputIsLight_.load(std::memory_order_relaxed)) {
      core::SubjectMatte::fromLight(ts_->subjectPicture);
      ts_->matte->reset();
    } else {
      (void)ts_->matte->apply(ts_->subjectPicture, kInputTextureSize);
    }
    pixels = ts_->subjectPicture.data();
  }
  // Top row first, and projectM takes a texture's first row as its top: no flip here (MilkDAWp2 ADR-0015).
  glBindTexture(GL_TEXTURE_2D, ts_->inputTexture);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kInputTextureSize, kInputTextureSize, GL_RGBA, GL_UNSIGNED_BYTE,
                  pixels);
  glBindTexture(GL_TEXTURE_2D, 0);
}

void Deck::renderFrame(std::int64_t videoTimeNs, bool recordTrace, std::uint32_t skipped, std::int64_t warmupStepNs) {
  auto& s = *ts_;
  const auto start = Clock::now();
  if (config_.pcm) {
    const std::size_t frames = config_.pcm(videoTimeNs, s.pcm.data(), s.pcm.size() / 2);
    if (frames > 0) {
      s.instance->addPcm(s.pcm.data(), frames, 2);
    }
  }
  // Animation time follows OBS video time (docs/04 section 5), scaled by look_speed. Warm-up frames step the preset's
  // clock without moving video time, so the first visible frame continues at full speed (it used to crawl for 3 ticks).
  const FrameInputs inputs = config_.inputs ? config_.inputs(videoTimeNs) : FrameInputs{};
  const std::int64_t stepNs = warmupStepNs > 0 ? warmupStepNs : (s.lastV < 0 ? 0 : std::max<std::int64_t>(videoTimeNs - s.lastV, 0));
  s.lastV = std::max(videoTimeNs, s.lastV);
  const double before = s.clock.time();
  const double now = s.clock.advance(static_cast<double>(stepNs) * 1e-9, inputs.speed);
  s.instance->setFrameTime(now);
  for (std::size_t k = 0; k < inputs.macros.size(); ++k) {
    s.instance->setPresetVariable(core::kMacroVariables[k], inputs.macros[k]);
  }
  // Zoom, rotation and trails are drawn by the OBS-side compositor, so a preset sees their neutral values.
  s.instance->setPresetVariable(core::kZoomVariable, 0.0);
  s.instance->setPresetVariable(core::kRotationVariable, 0.0);
  s.instance->setPresetVariable(core::kWarpVariable, 1.0);
  s.instance->setPresetVariable(core::kTrailsVariable, 0.0);
  s.instance->setPresetVariable(core::kDtVariable, now - before);
  s.instance->setPresetVariable(core::kBeatPhaseVariable, inputs.music.beatPhase);
  s.instance->setPresetVariable(core::kBarPhaseVariable, inputs.music.barPhase);
  s.instance->setPresetVariable(core::kBpmVariable, inputs.music.bpm);
  s.instance->setPresetVariable(core::kOnsetVariable, inputs.music.onset);
  burnIfRequested();
  uploadInput();
  s.publisher->beginFrame();
  const auto renderStart = Clock::now();
  s.instance->renderTo(s.publisher->target().framebuffer());
  const auto renderEnd = Clock::now();
  if (snapshotPending_.exchange(false, std::memory_order_acq_rel)) {
    takeSnapshot();
  }
  s.publisher->submit(++s.frameNumber, videoTimeNs);
  const auto pollStart = Clock::now();
  const int publishedNow = s.publisher->poll(static_cast<std::uint64_t>(config_.readbackWaitMs * 1e6), true);
  const double pollMs = msSince(pollStart);
  frames_.fetch_add(1, std::memory_order_relaxed);
  const FramePublisher::GpuSpan slowest = s.publisher->takeSlowestRetired(); // warm-up frames are discarded here
  if (recordTrace) {
    const std::size_t index = traceCount_.load(std::memory_order_relaxed);
    if (index < traces_.size()) {
      traces_[index] = FrameTrace{videoTimeNs,
                                  std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count(),
                                  static_cast<float>(msSince(start)),
                                  static_cast<float>(std::chrono::duration<double, std::milli>(renderEnd - renderStart).count()),
                                  static_cast<float>(pollMs),
                                  static_cast<std::uint8_t>(publishedNow),
                                  publishedNow != 0 ? static_cast<float>(s.publisher->lastGpuMs()) : -1.0F,
                                  publishedNow != 0 ? static_cast<float>(s.publisher->lastSubmitToPublishMs()) : -1.0F,
                                  skipped,
                                  static_cast<float>(slowest.ms),
                                  slowest.submitNs,
                                  slowest.retiredNs};
      traceCount_.store(index + 1, std::memory_order_release);
    }
  }
}

void Deck::executeLoad(const Command& command) {
  auto& s = *ts_;
  LoadRecord record;
  record.token = command.token;
  state_.store(DeckState::Preparing, std::memory_order_release);
  s.failure.clear();

  prepareInput(samplesInputTexture(*command.text), samplesSubject(*command.text));
  const auto start = Clock::now();
  record.startNs = std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count();
  s.instance->loadPresetData(command.text->c_str(), !command.hardCut);
  record.loadMs = msSince(start);
  record.ok = s.failure.empty();
  record.message = s.failure;

  if (record.ok) {
    // Warm-up: render a few frames off-screen so the driver's lazy compile and first-use costs are paid here.
    const std::int64_t baseV = latestV_.load(std::memory_order_relaxed);
    const std::int64_t interval = intervalNs_.load(std::memory_order_relaxed);
    for (int i = 0; i < config_.warmupFrames; ++i) {
      const auto warmStart = Clock::now();
      renderFrame(baseV, false, 0, interval);
      if (i < 3) {
        record.warmupMs[i] = msSince(warmStart);
      }
    }
    if (config_.warmupFrames > 0) {
      // READY means the GPU has actually run the warm-up frames. Without this, a driver that compiles lazily on a
      // worker thread (NVIDIA) holds the first visible frames back by hundreds of ms (measured, M2 notes).
      const auto gpuStart = Clock::now();
      const bool done = s.publisher->waitForNewest(static_cast<std::uint64_t>(config_.warmupGpuTimeoutMs * 1e6));
      record.gpuWaitMs = msSince(gpuStart);
      if (!done) {
        record.message = "GPU did not finish the warm-up frames in time";
      }
    }
  }
  record.endNs = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
  {
    const std::lock_guard lock(commandMutex_);
    loads_.push_back(record);
    // A newer request may already be queued: the deck is still Preparing then.
    if (commands_.empty()) {
      state_.store(record.ok ? DeckState::Ready : DeckState::Failed, std::memory_order_release);
    }
  }
  completedToken_.store(command.token, std::memory_order_release);
}

} // namespace milkdobs::engine
