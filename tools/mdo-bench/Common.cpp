// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Common.h"

#include <cmath>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

#include "milkdobs/core/Wav.h"

namespace bench {

Corpus loadCorpus(const fs::path& dir, std::uint32_t seed) {
  Corpus corpus;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end;
       it.increment(ec)) {
    if (ec) {
      break;
    }
    if (it->is_regular_file(ec) && it->path().extension() == ".milk") {
      corpus.files.push_back(it->path());
    }
  }
  std::sort(corpus.files.begin(), corpus.files.end()); // a stable base order before the seeded shuffle
  std::mt19937 rng(seed);
  std::shuffle(corpus.files.begin(), corpus.files.end(), rng);
  return corpus;
}

std::shared_ptr<const std::string> readText(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return std::make_shared<const std::string>(buffer.str());
}

milkdobs::engine::Deck::PcmProvider makePcmProvider(const fs::path& wav) {
  auto audio = std::make_shared<milkdobs::core::WavAudio>(milkdobs::core::readWavFile(wav.string()));
  struct Cursor {
    std::int64_t lastFrame = -1;
  };
  auto cursor = std::make_shared<Cursor>();
  return [audio, cursor](std::int64_t videoTimeNs, float* out, std::size_t maxFrames) -> std::size_t {
    const auto channels = static_cast<std::size_t>(audio->numChannels);
    const std::int64_t total = static_cast<std::int64_t>(audio->interleavedSamples.size() / channels);
    if (total <= 0) {
      return 0;
    }
    const auto position = static_cast<std::int64_t>(static_cast<double>(videoTimeNs) * 1e-9 * audio->sampleRate);
    if (cursor->lastFrame < 0 || position < cursor->lastFrame) {
      cursor->lastFrame = position;
      return 0;
    }
    std::size_t count = static_cast<std::size_t>(std::min<std::int64_t>(position - cursor->lastFrame, static_cast<std::int64_t>(maxFrames)));
    for (std::size_t i = 0; i < count; ++i) {
      const std::size_t frame = static_cast<std::size_t>((cursor->lastFrame + static_cast<std::int64_t>(i) + 1) % total);
      const float left = audio->interleavedSamples[frame * channels];
      const float right = channels > 1 ? audio->interleavedSamples[frame * channels + 1] : left;
      out[i * 2] = left;
      out[i * 2 + 1] = right;
    }
    cursor->lastFrame = position;
    return count;
  };
}

Stats summarize(std::vector<double> values) {
  Stats s;
  s.n = values.size();
  if (values.empty()) {
    return s;
  }
  std::sort(values.begin(), values.end());
  const auto at = [&](double q) {
    const auto index = static_cast<std::size_t>(std::min<double>(static_cast<double>(values.size() - 1), std::ceil(q * static_cast<double>(values.size())) - 1.0));
    return values[index];
  };
  s.p50 = at(0.50);
  s.p95 = at(0.95);
  s.p99 = at(0.99);
  s.max = values.back();
  double sum = 0;
  for (double v : values) {
    sum += v;
  }
  s.mean = sum / static_cast<double>(values.size());
  return s;
}

void sleepMs(double ms) {
  static thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (timer == nullptr) {
    std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(ms));
    return;
  }
  LARGE_INTEGER due;
  due.QuadPart = -static_cast<LONGLONG>(ms * 10000.0);
  SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
  WaitForSingleObject(timer, INFINITE);
}

std::string nowStamp() {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_s(&tm, &t);
  char buffer[32];
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &tm);
  return buffer;
}

bool writeFile(const fs::path& path, const std::string& text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return static_cast<bool>(out);
}

FakeObs::FakeObs(std::vector<milkdobs::engine::Deck*> decks, int fps)
    : decks_(std::move(decks)), intervalNs_(1'000'000'000LL / fps) {
  records_.reserve(60 * 3600); // an hour of ticks: no allocation while running
}

FakeObs::~FakeObs() { stop(); }

void FakeObs::start() { thread_ = std::thread([this] { run(); }); }

void FakeObs::start(Clock::time_point t0) {
  hasT0_ = true;
  t0_ = t0;
  thread_ = std::thread([this] { run(); });
}

void FakeObs::stop() {
  if (thread_.joinable()) {
    stop_.store(true);
    thread_.join();
  }
}

void FakeObs::run() {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
  const auto t0 = hasT0_ ? t0_ : Clock::now() + std::chrono::milliseconds(50);
  for (std::uint32_t tick = 0; !stop_.load(std::memory_order_acquire); ++tick) {
    const auto deadline = t0 + std::chrono::nanoseconds(static_cast<std::int64_t>(tick) * intervalNs_);
    for (;;) {
      const auto remaining = std::chrono::duration<double, std::milli>(deadline - Clock::now()).count();
      if (remaining <= 0.0) {
        break;
      }
      if (remaining > 2.0) {
        sleepMs(remaining - 1.5);
      }
    }
    const auto woke = Clock::now();
    const std::int64_t v = static_cast<std::int64_t>(tick) * intervalNs_;
    v_.store(v, std::memory_order_release);
    // Like the OBS source: take this tick's frame before waking the decks, so the publish cannot race the read.
    const int active = activeDeck.load(std::memory_order_acquire);
    const auto got = decks_[static_cast<std::size_t>(active)]->mailbox().acquire();
    for (auto* deck : decks_) {
      deck->tick(v, intervalNs_);
    }
    TickRecord record;
    record.tick = tick;
    record.wokeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(woke.time_since_epoch()).count();
    record.latenessUs = static_cast<float>(std::chrono::duration<double, std::micro>(woke - deadline).count());
    record.fresh = got.fresh ? 1 : 0;
    record.deck = static_cast<std::uint8_t>(active);
    record.frameNumber = got.frame != nullptr ? got.frame->number : 0;
    record.ageTicks = got.frame != nullptr ? static_cast<float>(static_cast<double>(v - got.frame->videoTimeNs) / static_cast<double>(intervalNs_)) : -1.0F;
    record.liveLoading = liveLoading.load(std::memory_order_acquire) ? 1 : 0;
    record.queued = got.queued;
    record.skipped = got.skipped;
    if (records_.size() < records_.capacity()) {
      records_.push_back(record);
    }
  }
}

} // namespace bench
