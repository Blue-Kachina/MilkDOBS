// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine/src/ProjectMLibrary.cpp and ProjectMInstance.cpp (JUCE removed).

#include "milkdobs/engine/ProjectM.h"

#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace milkdobs::engine {

namespace {

std::wstring widen(const std::string& text) {
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  std::wstring out(static_cast<std::size_t>(size > 0 ? size - 1 : 0), L'\0');
  if (size > 1) {
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
  }
  return out;
}

template <typename Fn>
void bind(HMODULE module, Fn& out, const char* name, std::string& missing) {
  out = reinterpret_cast<Fn>(GetProcAddress(module, name));
  if (out == nullptr) {
    missing += std::string(missing.empty() ? "" : ", ") + name;
  }
}

} // namespace

ProjectMLibrary::LoadResult ProjectMLibrary::load(const std::string& dllPath) {
  LoadResult result;
  HMODULE module = LoadLibraryExW(widen(dllPath).c_str(), nullptr,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (module == nullptr) {
    result.unavailableReason = "projectM could not be loaded from " + dllPath + " (error " +
                               std::to_string(GetLastError()) + ")";
    return result;
  }
  std::unique_ptr<ProjectMLibrary> lib(new ProjectMLibrary());
  lib->module_ = module;
  std::string missing;
  auto& f = lib->fn_;
  bind(module, f.createWithOpenGlLoadProc, "projectm_create_with_opengl_load_proc", missing);
  bind(module, f.destroy, "projectm_destroy", missing);
  bind(module, f.loadPresetFile, "projectm_load_preset_file", missing);
  bind(module, f.loadPresetData, "projectm_load_preset_data", missing);
  bind(module, f.setWindowSize, "projectm_set_window_size", missing);
  bind(module, f.setMeshSize, "projectm_set_mesh_size", missing);
  bind(module, f.setFps, "projectm_set_fps", missing);
  bind(module, f.setBeatSensitivity, "projectm_set_beat_sensitivity", missing);
  bind(module, f.setSoftCutDuration, "projectm_set_soft_cut_duration", missing);
  bind(module, f.setHardCutEnabled, "projectm_set_hard_cut_enabled", missing);
  bind(module, f.setPresetLocked, "projectm_set_preset_locked", missing);
  bind(module, f.setTextureSearchPaths, "projectm_set_texture_search_paths", missing);
  bind(module, f.pcmAddFloat, "projectm_pcm_add_float", missing);
  bind(module, f.pcmGetMaxSamples, "projectm_pcm_get_max_samples", missing);
  bind(module, f.setFrameTime, "projectm_set_frame_time", missing);
  bind(module, f.openglRenderFrameFbo, "projectm_opengl_render_frame_fbo", missing);
  bind(module, f.openglBurnTexture, "projectm_opengl_burn_texture", missing);
  bind(module, f.setPresetVariable, "projectm_set_preset_variable", missing);
  bind(module, f.setPresetSwitchFailedEventCallback, "projectm_set_preset_switch_failed_event_callback", missing);
  bind(module, f.setTextureLoadEventCallback, "projectm_set_texture_load_event_callback", missing);
  bind(module, f.setLogCallback, "projectm_set_log_callback", missing);
  bind(module, f.setLogLevel, "projectm_set_log_level", missing);
  bind(module, f.getVersionString, "projectm_get_version_string", missing);
  bind(module, f.freeString, "projectm_free_string", missing);
  if (!missing.empty()) {
    result.unavailableReason = "projectM is missing: " + missing +
                               (missing.find("projectm_set_preset_variable") != std::string::npos
                                    ? " (a stock projectM: the MilkDOBS build with patch 0001 is required)"
                                    : "");
    return result; // ~ProjectMLibrary unloads the module
  }
  if (const char* text = f.getVersionString()) {
    lib->version_ = text;
    f.freeString(text);
  }
  result.library = std::move(lib);
  return result;
}

ProjectMLibrary::~ProjectMLibrary() {
  if (module_ != nullptr) {
    FreeLibrary(static_cast<HMODULE>(module_));
  }
}

std::unique_ptr<ProjectMInstance> ProjectMInstance::create(std::shared_ptr<const ProjectMLibrary> library,
                                                           const Settings& settings, std::string& error) {
  const auto& fn = library->functions();
  // Null load proc: projectM's own resolver (glad + wglGetProcAddress) resolves against the context that
  // is current now. Only the first create in the process initialises the resolver (docs/04 T23).
  ProjectMHandle handle = fn.createWithOpenGlLoadProc(nullptr, nullptr);
  if (handle == nullptr) {
    error = "projectm_create_with_opengl_load_proc() returned null (no current GL context, or GL older than 3.3)";
    return nullptr;
  }
  std::unique_ptr<ProjectMInstance> instance(new ProjectMInstance(std::move(library), handle));
  fn.setMeshSize(handle, static_cast<std::size_t>(settings.meshWidth), static_cast<std::size_t>(settings.meshHeight));
  fn.setFps(handle, settings.fps);
  fn.setBeatSensitivity(handle, settings.beatSensitivity);
  fn.setSoftCutDuration(handle, settings.softCutSeconds);
  // We decide when presets change: projectM's own timer and hard-cut detector stay off.
  fn.setHardCutEnabled(handle, false);
  fn.setPresetLocked(handle, true);
  if (!settings.textureSearchPaths.empty()) {
    std::vector<const char*> paths;
    paths.reserve(settings.textureSearchPaths.size());
    for (const auto& path : settings.textureSearchPaths) {
      paths.push_back(path.c_str());
    }
    fn.setTextureSearchPaths(handle, paths.data(), paths.size());
  }
  instance->setOutputSize(settings.width, settings.height);
  return instance;
}

ProjectMInstance::ProjectMInstance(std::shared_ptr<const ProjectMLibrary> library, ProjectMHandle handle)
    : library_(std::move(library)), handle_(handle) {}

ProjectMInstance::~ProjectMInstance() { library_->functions().destroy(handle_); }

void ProjectMInstance::setOutputSize(int width, int height) {
  width = std::max(width, 1);
  height = std::max(height, 1);
  if (width == width_ && height == height_) {
    return;
  }
  width_ = width;
  height_ = height;
  library_->functions().setWindowSize(handle_, static_cast<std::size_t>(width), static_cast<std::size_t>(height));
}

void ProjectMInstance::addPcm(const float* interleaved, std::size_t frames, int channels) {
  if (frames == 0) {
    return;
  }
  library_->functions().pcmAddFloat(handle_, interleaved, static_cast<unsigned int>(frames), channels >= 2 ? 2 : 1);
}

unsigned int ProjectMInstance::maxPcmSamples() const { return library_->functions().pcmGetMaxSamples(); }

void ProjectMInstance::loadPresetData(const char* data, bool smoothTransition) {
  library_->functions().loadPresetData(handle_, data, smoothTransition);
}

void ProjectMInstance::setFrameTime(double seconds) { library_->functions().setFrameTime(handle_, seconds); }

void ProjectMInstance::renderTo(std::uint32_t fbo) { library_->functions().openglRenderFrameFbo(handle_, fbo); }

void ProjectMInstance::burnTexture(std::uint32_t texture) {
  library_->functions().openglBurnTexture(handle_, texture, 0, 0, width_, height_);
}

void ProjectMInstance::setPresetVariable(const char* name, double value) {
  library_->functions().setPresetVariable(handle_, name, value);
}

void ProjectMInstance::setPresetSwitchFailedCallback(ProjectMPresetSwitchFailedCallback callback, void* userData) {
  library_->functions().setPresetSwitchFailedEventCallback(handle_, callback, userData);
}

void ProjectMInstance::setTextureLoadCallback(ProjectMTextureLoadCallback callback, void* userData) {
  library_->functions().setTextureLoadEventCallback(handle_, callback, userData);
}

} // namespace milkdobs::engine
