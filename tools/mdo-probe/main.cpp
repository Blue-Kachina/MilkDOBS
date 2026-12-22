// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// mdo-probe (docs/10 M0): what can this machine do for MilkDOBS?
//   1. Loads projectM at run time and checks every required symbol.
//   2. Creates a root GL context and two shared deck contexts (hidden windows),
//      proves the share group works across threads.
//   3. Prints GL_RENDERER / version, and whether WGL_NV_DX_interop2 exists.
//   4. Lists DXGI adapters and which one the GL renderer matches.
//
// It prints `key: value` lines for progress.md and exits 0 only if everything
// required is present. It never touches OBS, the registry or any user profile.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <GL/gl.h>
#include <dxgi.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

// Types and tokens that opengl32's GL 1.1 header does not carry.
using WglCreateContextAttribsARB = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
using WglGetExtensionsStringARB = const char*(WINAPI*)(HDC);
constexpr int kWglContextMajorVersion = 0x2091;
constexpr int kWglContextMinorVersion = 0x2092;
constexpr int kWglContextProfileMask = 0x9126;
constexpr int kWglContextCoreProfileBit = 0x00000001;

// The functions projectM must export (docs/09 "Symbols we need" plus what MilkDAWp2's ProjectMLibrary loads).
const char* const kRequiredSymbols[] = {
    "projectm_create_with_opengl_load_proc",
    "projectm_destroy",
    "projectm_free_string",
    "projectm_get_beat_sensitivity",
    "projectm_get_version_string",
    "projectm_load_preset_data",
    "projectm_load_preset_file",
    "projectm_opengl_burn_texture",
    "projectm_opengl_render_frame",
    "projectm_opengl_render_frame_fbo",
    "projectm_pcm_add_float",
    "projectm_pcm_get_max_samples",
    "projectm_set_beat_sensitivity",
    "projectm_set_fps",
    "projectm_set_frame_time",
    "projectm_set_hard_cut_enabled",
    "projectm_set_log_callback",
    "projectm_set_log_level",
    "projectm_set_mesh_size",
    "projectm_set_preset_locked",
    "projectm_set_preset_switch_failed_event_callback",
    "projectm_set_preset_variable", // the MilkDOBS/MilkDAWp patch (0001): absent in a stock projectM
    "projectm_set_soft_cut_duration",
    "projectm_set_texture_load_event_callback",
    "projectm_set_texture_search_paths",
    "projectm_set_window_size",
};

std::string narrow(const wchar_t* text) {
  if (text == nullptr || *text == L'\0') {
    return {};
  }
  const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<std::size_t>(size > 0 ? size - 1 : 0), '\0');
  if (size > 1) {
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
  }
  return out;
}

std::wstring widen(const char* text) {
  const int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
  std::wstring out(static_cast<std::size_t>(size > 0 ? size - 1 : 0), L'\0');
  if (size > 1) {
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), size);
  }
  return out;
}

void out(const char* key, const std::string& value) { std::printf("%s: %s\n", key, value.c_str()); }

std::string lastError() { return "error " + std::to_string(GetLastError()); }

struct Window {
  HWND hwnd = nullptr;
  HDC dc = nullptr;
};

const wchar_t* const kClassName = L"MilkDOBSProbeWindow";

bool registerClass() {
  WNDCLASSW wc{};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kClassName;
  wc.style = CS_OWNDC;
  return RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

// A hidden WS_POPUP window per context, as docs/09 says (one window per context).
bool makeWindow(Window& w) {
  w.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
  if (w.hwnd == nullptr) {
    return false;
  }
  w.dc = GetDC(w.hwnd);
  PIXELFORMATDESCRIPTOR pfd{};
  pfd.nSize = sizeof(pfd);
  pfd.nVersion = 1;
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 32;
  const int format = ChoosePixelFormat(w.dc, &pfd);
  return format != 0 && SetPixelFormat(w.dc, format, &pfd) != FALSE;
}

void destroyWindow(Window& w) {
  if (w.hwnd != nullptr) {
    if (w.dc != nullptr) {
      ReleaseDC(w.hwnd, w.dc);
    }
    DestroyWindow(w.hwnd);
  }
  w = {};
}

struct ProbeResult {
  bool ok = true;
  void fail(const std::string& why) {
    ok = false;
    out("FAIL", why);
  }
};

} // namespace

int main(int argc, char** argv) {
  ProbeResult result;
  std::string projectmPath = "projectM-4.dll";
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--projectm") == 0 && i + 1 < argc) {
      projectmPath = argv[++i];
    } else if (std::strcmp(argv[i], "--help") == 0) {
      std::printf("mdo-probe [--projectm <path to projectM-4.dll>]\n");
      return 0;
    }
  }

  // --- 1. projectM, loaded at run time -------------------------------------------------
  out("projectm_path", projectmPath);
  HMODULE lib = LoadLibraryExW(widen(projectmPath.c_str()).c_str(), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (lib == nullptr) {
    out("projectm_loaded", "no (" + lastError() + ")");
    result.fail("projectM could not be loaded: status would be NoProjectM");
  } else {
    out("projectm_loaded", "yes");
    int present = 0;
    std::string missing;
    for (const char* name : kRequiredSymbols) {
      if (GetProcAddress(lib, name) != nullptr) {
        ++present;
      } else {
        missing += std::string(missing.empty() ? "" : ", ") + name;
      }
    }
    out("projectm_symbols", std::to_string(present) + " of " + std::to_string(std::size(kRequiredSymbols)));
    if (!missing.empty()) {
      out("projectm_missing", missing);
      result.fail("missing symbols: " + missing +
                  (missing.find("projectm_set_preset_variable") != std::string::npos ? " (stock build: needs the MilkDOBS projectM)" : ""));
    }
    using VersionFn = const char*(*)();
    using FreeFn = void (*)(const char*);
    if (const auto version = reinterpret_cast<VersionFn>(GetProcAddress(lib, "projectm_get_version_string"))) {
      const char* text = version();
      out("projectm_version", text != nullptr ? text : "(null)");
      if (const auto release = reinterpret_cast<FreeFn>(GetProcAddress(lib, "projectm_free_string"))) {
        release(text);
      }
    }
    // The imports our DLL pulls in are checked by `dumpbin /dependents` (T71), not here.
  }

  // --- 2. GL contexts: a root and two shared deck contexts --------------------------------
  if (!registerClass()) {
    result.fail("window class registration failed: " + lastError());
    return 2;
  }
  Window bootstrap;
  Window root;
  Window deckA;
  Window deckB;
  HGLRC rootContext = nullptr;
  HGLRC contextA = nullptr;
  HGLRC contextB = nullptr;

  if (!makeWindow(bootstrap)) {
    result.fail("hidden window failed: " + lastError());
    return 2;
  }
  // wglCreateContextAttribsARB can only be fetched with a context current: use a throwaway legacy one.
  HGLRC legacy = wglCreateContext(bootstrap.dc);
  if (legacy == nullptr || !wglMakeCurrent(bootstrap.dc, legacy)) {
    result.fail("legacy WGL context failed: " + lastError());
    return 2;
  }
  const auto createAttribs = reinterpret_cast<WglCreateContextAttribsARB>(wglGetProcAddress("wglCreateContextAttribsARB"));
  const auto getExtensions = reinterpret_cast<WglGetExtensionsStringARB>(wglGetProcAddress("wglGetExtensionsStringARB"));
  std::string wglExtensions = getExtensions != nullptr ? getExtensions(bootstrap.dc) : "";
  wglMakeCurrent(nullptr, nullptr);
  wglDeleteContext(legacy);

  const auto has = [&](const char* name) { return (" " + wglExtensions + " ").find(std::string(" ") + name + " ") != std::string::npos; };
  out("wgl_create_context_attribs", createAttribs != nullptr ? "yes" : "no");
  out("WGL_NV_DX_interop2", has("WGL_NV_DX_interop2") ? "yes" : "no");
  out("WGL_NV_DX_interop", has("WGL_NV_DX_interop") ? "yes" : "no");
  if (createAttribs == nullptr) {
    result.fail("wglCreateContextAttribsARB is unavailable: no GL 3.3 core contexts");
  } else if (makeWindow(root) && makeWindow(deckA) && makeWindow(deckB)) {
    const int attribs[] = {kWglContextMajorVersion, 3, kWglContextMinorVersion, 3, kWglContextProfileMask,
                           kWglContextCoreProfileBit, 0};
    rootContext = createAttribs(root.dc, nullptr, attribs);
    if (rootContext != nullptr) {
      contextA = createAttribs(deckA.dc, rootContext, attribs); // shares with the root
      contextB = createAttribs(deckB.dc, rootContext, attribs);
    }
    out("root_context", rootContext != nullptr ? "created" : "FAILED (" + lastError() + ")");
    out("deck_context_a", contextA != nullptr ? "created, shared" : "FAILED (" + lastError() + ")");
    out("deck_context_b", contextB != nullptr ? "created, shared" : "FAILED (" + lastError() + ")");
    if (rootContext == nullptr || contextA == nullptr || contextB == nullptr) {
      result.fail("GL 3.3 core share group could not be created");
    }
  } else {
    result.fail("hidden windows for the contexts failed: " + lastError());
  }

  std::string glRenderer;
  if (rootContext != nullptr && contextA != nullptr && contextB != nullptr) {
    if (!wglMakeCurrent(root.dc, rootContext)) {
      result.fail("root context could not be made current: " + lastError());
    } else {
      const auto str = [](GLenum name) {
        const auto* p = reinterpret_cast<const char*>(glGetString(name));
        return std::string(p != nullptr ? p : "(null)");
      };
      glRenderer = str(GL_RENDERER);
      out("GL_RENDERER", glRenderer);
      out("GL_VENDOR", str(GL_VENDOR));
      out("GL_VERSION", str(GL_VERSION));

      // Share proof: a texture created in the root must be visible to each deck context, on its own thread.
      GLuint texture = 0;
      glGenTextures(1, &texture);
      glBindTexture(GL_TEXTURE_2D, texture);
      const unsigned char pixel[4] = {1, 2, 3, 4};
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
      glFinish();
      wglMakeCurrent(nullptr, nullptr);

      std::atomic<int> seen{0};
      const auto checkOn = [&](HDC dc, HGLRC context) {
        if (wglMakeCurrent(dc, context)) {
          if (glIsTexture(texture) != GL_FALSE) {
            seen.fetch_add(1);
          }
          wglMakeCurrent(nullptr, nullptr);
        }
      };
      std::thread threadA(checkOn, deckA.dc, contextA);
      std::thread threadB(checkOn, deckB.dc, contextB);
      threadA.join();
      threadB.join();
      out("share_group_visible_on_deck_threads", std::to_string(seen.load()) + " of 2");
      if (seen.load() != 2) {
        result.fail("a texture made in the root context was not visible in a deck context");
      }
      wglMakeCurrent(root.dc, rootContext);
      glDeleteTextures(1, &texture);
      wglMakeCurrent(nullptr, nullptr);
    }
  }

  // --- 3. DXGI adapters, and which one GL runs on -----------------------------------------------
  IDXGIFactory1* factory = nullptr;
  if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory != nullptr) {
    int index = 0;
    IDXGIAdapter1* adapter = nullptr;
    bool matched = false;
    while (factory->EnumAdapters1(static_cast<UINT>(index), &adapter) != DXGI_ERROR_NOT_FOUND) {
      DXGI_ADAPTER_DESC1 desc{};
      adapter->GetDesc1(&desc);
      const std::string name = narrow(desc.Description);
      char luid[40];
      std::snprintf(luid, sizeof(luid), "%08lx:%08lx", static_cast<unsigned long>(desc.AdapterLuid.HighPart),
                    static_cast<unsigned long>(desc.AdapterLuid.LowPart));
      const bool software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
      const bool sameAsGl = !glRenderer.empty() && glRenderer.find(name) != std::string::npos;
      matched = matched || sameAsGl;
      out(("dxgi_adapter_" + std::to_string(index)).c_str(),
          name + " | luid " + luid + " | vendor 0x" + [&] {
            char v[16];
            std::snprintf(v, sizeof(v), "%04x", desc.VendorId);
            return std::string(v);
          }() + " | vram " + std::to_string(desc.DedicatedVideoMemory / (1024 * 1024)) + " MB" +
              (software ? " | software" : "") + (sameAsGl ? " | MATCHES GL_RENDERER" : ""));
      adapter->Release();
      ++index;
    }
    factory->Release();
    // GL_RENDERER strings often decorate the name ("NVIDIA GeForce RTX ... /PCIe/SSE2"), so a miss is reported, not failed.
    out("gl_matches_a_dxgi_adapter", matched ? "yes" : "no (compare the names above by eye)");
    out("note", "OBS's own adapter (gs_get_device_obj LUID) is compared inside OBS, not here");
  } else {
    out("dxgi", "factory could not be created");
  }

  // --- cleanup -----------------------------------------------------------------------------------
  wglMakeCurrent(nullptr, nullptr);
  for (HGLRC context : {contextA, contextB, rootContext}) {
    if (context != nullptr) {
      wglDeleteContext(context);
    }
  }
  for (Window* w : {&deckA, &deckB, &root, &bootstrap}) {
    destroyWindow(*w);
  }
  if (lib != nullptr) {
    FreeLibrary(lib);
  }

  out("result", result.ok ? "PASS" : "FAIL");
  return result.ok ? 0 : 1;
}
