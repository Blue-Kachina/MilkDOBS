// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine/ProjectMLibrary.h and ProjectMInstance.h (JUCE removed; Win32 loader).

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace milkdobs::engine {

/// Opaque `projectm_handle`. Never dereferenced here.
using ProjectMHandle = void*;

using ProjectMPresetSwitchFailedCallback = void (*)(const char* presetFilename, const char* message, void* userData);
/// `projectm_texture_load_data` (4.2 callbacks.h). A texture given by ID is sampled every frame but stays ours: projectM
/// wraps it as not owned (TextureManager::TryLoadingTexture; its header comment is stale). Its first row is the TOP.
struct ProjectMTextureLoadData {
  const unsigned char* data = nullptr;
  unsigned int width = 0;
  unsigned int height = 0;
  unsigned int channels = 0;
  unsigned int textureId = 0;
};
/// Called on the deck's thread while a preset loads, for each texture it names that projectM does not hold yet. The name
/// comes without `sampler_` and without a wrap/filter prefix. Leaving `data` alone lets projectM look on disk.
using ProjectMTextureLoadCallback = void (*)(const char* textureName, ProjectMTextureLoadData* data, void* userData);
using ProjectMLogCallback = void (*)(const char* message, int logLevel, void* userData);

/// projectM 4.2 C API actually used. Resolved by name at run time and never linked at build time
/// (CLAUDE.md, docs/09: the patched projectM is loaded dynamically).
struct ProjectMFunctions {
  ProjectMHandle (*createWithOpenGlLoadProc)(void* (*loadProc)(const char*, void*), void* userData) = nullptr;
  void (*destroy)(ProjectMHandle) = nullptr;
  void (*loadPresetFile)(ProjectMHandle, const char* filename, bool smoothTransition) = nullptr;
  void (*loadPresetData)(ProjectMHandle, const char* data, bool smoothTransition) = nullptr;
  void (*setWindowSize)(ProjectMHandle, std::size_t width, std::size_t height) = nullptr;
  void (*setMeshSize)(ProjectMHandle, std::size_t width, std::size_t height) = nullptr;
  void (*setFps)(ProjectMHandle, std::int32_t fps) = nullptr;
  void (*setBeatSensitivity)(ProjectMHandle, float) = nullptr;
  void (*setSoftCutDuration)(ProjectMHandle, double seconds) = nullptr;
  void (*setHardCutEnabled)(ProjectMHandle, bool) = nullptr;
  void (*setPresetLocked)(ProjectMHandle, bool) = nullptr;
  void (*setTextureSearchPaths)(ProjectMHandle, const char** paths, std::size_t count) = nullptr;
  void (*pcmAddFloat)(ProjectMHandle, const float* samples, unsigned int count, std::int32_t channels) = nullptr;
  unsigned int (*pcmGetMaxSamples)() = nullptr;
  void (*setFrameTime)(ProjectMHandle, double secondsSinceFirstFrame) = nullptr;
  void (*openglRenderFrameFbo)(ProjectMHandle, std::uint32_t framebufferObjectId) = nullptr;
  void (*openglBurnTexture)(ProjectMHandle, std::uint32_t texture, int left, int top, int width, int height) = nullptr;
  void (*setPresetVariable)(ProjectMHandle, const char* name, double value) = nullptr; // our patch 0001
  void (*setPresetSwitchFailedEventCallback)(ProjectMHandle, ProjectMPresetSwitchFailedCallback, void*) = nullptr;
  void (*setTextureLoadEventCallback)(ProjectMHandle, ProjectMTextureLoadCallback, void*) = nullptr;
  void (*setLogCallback)(ProjectMLogCallback, bool currentThreadOnly, void*) = nullptr;
  void (*setLogLevel)(int logLevel, bool currentThreadOnly) = nullptr;
  const char* (*getVersionString)() = nullptr;
  void (*freeString)(const char*) = nullptr;
};

/// One loaded copy of the patched projectM. Failure is an ordinary value (status NoProjectM).
class ProjectMLibrary {
public:
  struct LoadResult {
    std::shared_ptr<const ProjectMLibrary> library; // null when unavailable
    std::string unavailableReason;                  // empty when library is non-null
  };

  /// Loads `dllPath` (an absolute path; the DLL's own directory is searched for its dependencies).
  /// Names every missing symbol in the reason, and says so when the stock projectM (no patch 0001) is found.
  [[nodiscard]] static LoadResult load(const std::string& dllPath);

  ~ProjectMLibrary();
  ProjectMLibrary(const ProjectMLibrary&) = delete;
  ProjectMLibrary& operator=(const ProjectMLibrary&) = delete;

  [[nodiscard]] const ProjectMFunctions& functions() const noexcept { return fn_; }
  [[nodiscard]] const std::string& version() const noexcept { return version_; }

private:
  ProjectMLibrary() = default;
  void* module_ = nullptr;
  ProjectMFunctions fn_;
  std::string version_;
};

/// One projectM instance. Create, use and destroy it on one thread: its deck's GL thread, with that
/// deck's GL context current (CLAUDE.md "projectM state belongs to one thread").
class ProjectMInstance {
public:
  struct Settings {
    int width = 1280;
    int height = 720;
    int fps = 60;
    int meshWidth = 32;
    int meshHeight = 24;
    float beatSensitivity = 1.0F;
    double softCutSeconds = 0.0;
    std::vector<std::string> textureSearchPaths;
  };

  [[nodiscard]] static std::unique_ptr<ProjectMInstance> create(std::shared_ptr<const ProjectMLibrary> library,
                                                                const Settings& settings, std::string& error);
  ~ProjectMInstance();
  ProjectMInstance(const ProjectMInstance&) = delete;
  ProjectMInstance& operator=(const ProjectMInstance&) = delete;

  void setOutputSize(int width, int height);
  void addPcm(const float* interleaved, std::size_t frames, int channels);
  void loadPresetData(const char* data, bool smoothTransition);
  void setFrameTime(double seconds);
  void renderTo(std::uint32_t fbo);
  void burnTexture(std::uint32_t texture);
  /// Patch 0001: a variable every preset can read. Set it before the frame that should see it.
  void setPresetVariable(const char* name, double value);
  void setPresetSwitchFailedCallback(ProjectMPresetSwitchFailedCallback callback, void* userData);
  /// A texture handed over must outlive this instance.
  void setTextureLoadCallback(ProjectMTextureLoadCallback callback, void* userData);
  [[nodiscard]] unsigned int maxPcmSamples() const;

private:
  ProjectMInstance(std::shared_ptr<const ProjectMLibrary> library, ProjectMHandle handle);
  std::shared_ptr<const ProjectMLibrary> library_;
  ProjectMHandle handle_;
  int width_ = 0;
  int height_ = 0;
};

} // namespace milkdobs::engine
