# 13 · Research and evidence register

[Start](../README.md) / [Decisions](01-product.md) / [Verification](11-verification.md)

**Reviewed 20 December 2026.**
- **API references** describe contracts.
- **Links to master** describe a snapshot and can move. At M0, replace them in the build record with commit permalinks for the pinned OBS version.
- **Items marked *unverified*** need confirming on the bench or by reading the source before anything depends on them.

## OBS Studio

| ID | Finding and consequence | References |
|---|---|---|
| O1 | Latest stable: 33.0.3 (22 Nov 2026). Pre-release: 33.1.0-beta1 (4 Dec 2026), with no later 33.1 tag at review. Qualify stable first, and the beta separately. | [Releases](https://github.com/obsproject/obs-studio/releases) · [33.1.0-beta1](https://github.com/obsproject/obs-studio/releases/tag/33.1.0-beta1) |
| O2 | 33.1 adds a VST3 filter host (PR #12752) and ASIO input (PR #12733). The VST3 host handles **audio effects only** (no instruments or MIDI) and has no video path. The VST2 filter stays. | [VST3 PR](https://github.com/obsproject/obs-studio/pull/12752) · [ASIO PR](https://github.com/obsproject/obs-studio/pull/12733) · [obs-vst](https://github.com/obsproject/obs-studio/tree/master/plugins/obs-vst) |
| O3 | VST3 host details (from a mirror of the PR summary): main bus plus an optional sidechain, chunks of 480 samples, editor in Qt, Linux X11 only, not in the Flatpak. A VST3 can't be MilkDOBS's video path. | [PR summary mirror](https://obs-versions.com/community/pulls/12752) · [News](https://www.linuxcompatible.org/story/obs-studio-331beta1-adds-native-vst3-and-asio-audio-support/) |
| O4 | `obs_source_add_audio_capture_callback(source, cb, param)`; the callback is `(void*, obs_source_t*, const struct audio_data*, bool muted)`. It is called from `source_output_audio_data` **after filters and before volume**, on the thread that outputs the source's audio (never the graphics thread). If a filter drops the buffer, there's no callback. *Unverified:* whether the timestamps include the user's sync offset (T15). | [obs.h](https://github.com/obsproject/obs-studio/blob/master/libobs/obs.h) · [obs-source.c](https://github.com/obsproject/obs-studio/blob/master/libobs/obs-source.c) |
| O5 | `obs_add_raw_audio_callback(mix_idx, conversion, cb, param)` exists since 27.2. It gives the mix for a track, after volume. (The docs misname the remove function.) | [obs.h](https://github.com/obsproject/obs-studio/blob/master/libobs/obs.h) · [Core API](https://docs.obsproject.com/reference-core) |
| O6 | `obs_frontend_add_dock_by_id(id, title, QWidget*)` and `obs_frontend_add_custom_qdock` exist since 30.0. **`obs_frontend_add_dock` was removed in 32.0** (it was deprecated in 31.x). | [Frontend API](https://docs.obsproject.com/reference-frontend-api) · [obs-frontend-api.h](https://github.com/obsproject/obs-studio/blob/master/frontend/api/obs-frontend-api.h) · [obs-ptz migration issue](https://github.com/glikely/obs-ptz/issues/186) |
| O7 | Graphics:<br>• `gs_texture_create(w,h,fmt,levels,data,flags)` with `GS_DYNAMIC`, `GS_SHARED_TEX`, `GS_SHARED_KM_TEX`;<br>• `gs_texture_set_image(tex,data,linesize,invert)`;<br>• Windows: `gs_texture_open_shared`, `gs_texture_open_nt_shared` (27.2+), `gs_texture_get_shared_handle`, `gs_texture_acquire_sync` / `release_sync`;<br>• `gs_texture_create_from_iosurface` (macOS);<br>• `gs_texture_create_from_dmabuf` (Linux, 27.0+). | [graphics.h](https://github.com/obsproject/obs-studio/blob/master/libobs/graphics/graphics.h) · [Graphics docs](https://docs.obsproject.com/graphics) · [d3d11 texture](https://github.com/obsproject/obs-studio/blob/master/libobs-d3d11/d3d11-texture2d.cpp) |
| O8 | Hotkeys: `obs_hotkey_register_source` and `obs_hotkey_pair_register_source`, plus `obs_hotkey_register_frontend`. Plugins must build against the oldest OBS they support. OBS 32 deprecated `obs_properties_add_button` in favour of `add_button2`. | [obs-hotkey.h](https://github.com/obsproject/obs-studio/blob/master/libobs/obs-hotkey.h) · [Plugin guide](https://docs.obsproject.com/plugins) |
| O9 | obs-websocket vendor API: a single header `obs-websocket-api.h` with static inline wrappers over the proc handler. `obs_websocket_register_vendor` must be called from `obs_module_post_load`. Also `obs_websocket_vendor_register_request` and `obs_websocket_vendor_emit_event`. *Unverified:* the exact version that introduced it (ws 5 / OBS 28). | [obs-websocket-api.h](https://github.com/obsproject/obs-websocket/blob/master/lib/obs-websocket-api.h) |
| O10 | `obs64.exe` exports `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance` (frontend `OBSApp.cpp`), so in-process GL is pushed to the dGPU on hybrid laptops. Check with `mdo-probe`. | [OBSApp.cpp](https://github.com/obsproject/obs-studio/blob/master/frontend/OBSApp.cpp) |
| O11 | `obs_get_video_frame_time()` returns the ns timestamp of the frame being rendered (the scheduled time, not wall-clock). `obs_get_frame_interval_ns()` exists. `obs_get_video_info()` returns `fps_num`/`fps_den`. Neither of the first two is documented. Pin them through the header. | [obs.c](https://github.com/obsproject/obs-studio/blob/master/libobs/obs.c) |
| O12 | obs-plugintemplate: the buildspec pins obs-studio 31.1.1 plus obs-deps and Qt6 (2025-07). It has the `ENABLE_FRONTEND_API` and `ENABLE_QT` options. The template looks stale; check for updates at M0. | [Template](https://github.com/obsproject/obs-plugintemplate) · [buildspec.json](https://github.com/obsproject/obs-plugintemplate/blob/master/buildspec.json) |
| O13 | The OBS resource policy requires plugins to be GPL-compatible and provide source access. | [Resource and IP policy](https://obsproject.com/forum/threads/forum-resource-and-ip-policy.178569/) |
| O14 | `obs_source_get_uuid` exists since **29.1**. Use the UUID as the strip identity and for audio-source references. | [Source API](https://docs.obsproject.com/reference-sources) |
| O15 | `obs_source_active` means the source is in Program. `obs_source_showing` means it is shown anywhere (preview, projectors). Frontend events: `SCENE_CHANGED` and `PREVIEW_SCENE_CHANGED`. | [obs.h](https://github.com/obsproject/obs-studio/blob/master/libobs/obs.h) · [Frontend API](https://docs.obsproject.com/reference-frontend-api) |

## Graphics and interop

| ID | Finding and consequence | References |
|---|---|---|
| G1 | WGL_NV_DX_interop2 shares D3D11 resources with GL, with explicit lock and unlock. Registration fails when the GL and D3D devices are on different GPUs, so we detect that and fall back. | [Spec](https://registry.khronos.org/OpenGL/extensions/NV/WGL_NV_DX_interop2.txt) · [NVIDIA forum: different-GPU failure](https://forums.developer.nvidia.com/t/nv-dx-interop-error-0xc007006e-on-wglDXRegisterObjectNV/72559) |
| G2 | OBS's own `win-capture/graphics-hook/gl-capture.c` uses `wglDXOpenDeviceNV` and related calls to move GL frames into D3D shared textures. This is a proven pattern in the OBS ecosystem. libobs-opengl doesn't use it. | [gl-capture.c](https://github.com/obsproject/obs-studio/blob/master/plugins/win-capture/graphics-hook/gl-capture.c) |
| G3 | The OBS forum discusses raw GL in plugins. Running a foreign GL workload on OBS's context leaks state, which is why we use our own contexts. | [Forum thread](https://obsproject.com/forum/threads/access-directly-to-opengl-in-plugins.113800/) |
| G4 | ANGLE (GLES over D3D11) is an alternative zero-copy route through shared D3D textures. It isn't used in v1: the compile chain gets longer, and it is a separate GL implementation to qualify. *Research spike only.* | [ANGLE](https://chromium.googlesource.com/angle/angle) |
| G5 | OBS 32.0 added an experimental Metal renderer on macOS. OpenGL is still the default. MilkDOBS uses IOSurface on macOS; untested on Metal. | [OBS blog: new renderer](https://obsproject.com/blog/obs-studio-gets-a-new-renderer) |
| G6 | Using `OBS_SOURCE_CUSTOM_DRAW` passes a NULL effect to `video_render`; the source draws with its own effect. | [obs-source.h](https://github.com/obsproject/obs-studio/blob/master/libobs/obs-source.h) |

## projectM and MilkDAWp2 (local evidence, checked 20 Dec 2026)

| ID | Finding and consequence | Where |
|---|---|---|
| P1 | MilkDAWp2's REAPER/Cubase rejection came from linking projectM at build time, which pulled in external zlib/libpng DLLs that collided with other plugins. It was fixed by loading at run time. Do the same in MilkDOBS. | MilkDAWp2 `engine/CMakeLists.txt` comments; ADR-0008 |
| P2 | projectM at the pin has no asynchronous preset loading, no program-binary cache and no use of `KHR_parallel_shader_compile`. | Search of the vcpkg buildtree source `C:\vcpkg\buildtrees\projectm\src\da2ffac817-*\src\libprojectM` |
| P3 | `ProjectM::LoadPresetData` → `PurgeTextures`, `CreatePresetFromStream` (parse), `StartPresetTransition` → `preset->Initialize(renderContext)`, all synchronous. | `src/libprojectM/ProjectM.cpp` (`LoadPresetData`, `StartPresetTransition`) |
| P4 | `MilkdropShader::LoadTexturesAndCompile` resolves samplers through `TextureManager::GetTexture` (disk decode on a miss), then runs `TranspileHLSLShader` (hlslparser), then `CompileProgram`. | `src/libprojectM/MilkdropPreset/MilkdropShader.cpp` |
| P5 | `Shader::CompileProgram` calls `glCompileShader` or `glLinkProgram`, then **immediately** `glGetShaderiv(GL_COMPILE_STATUS)` / `glGetProgramiv(GL_LINK_STATUS)`, which makes the driver finish compiling before it returns. | `src/libprojectM/Renderer/Shader.cpp` |
| P6 | `projectm_opengl_burn_texture(instance, texture, left, top, width, height)` (4.2): "Burn-in the provided texture into the active preset(s) main texture." Used for continuity at a take. `projectm_set_preset_start_clean` exists too. | `src/api/include/projectM-4/render_opengl.h`, `parameters.h` |
| P7 | The overlay pins master `1e7ef7803b69024d1e0656705670adda2ffac817` (2026-09-10), plus `0001-set-preset-variable.patch` (ADR-0012). A stock projectM fails to load. Each projectM instance has its own shader cache and texture manager (render context), so instances on separate threads don't share mutable state; the `MilkdropStaticShaders` singleton is checked by T23. | MilkDAWp2 `vcpkg-overlays/projectm/portfile.cmake`; projectM `BlurTexture.cpp` (`renderContext.shaderCache`) |
| P8 | MilkDAWp2 loads presets on its render thread (`RenderEngine.cpp` around line 830), at most one per frame, and calls `glFinish` every frame. Its readback uses double PBOs (lines 314–372). The macOS offscreen context is a stub (`OffscreenGLContext.cpp` around line 346). | MilkDAWp2 `engine/src/` |

## Ecosystem and alternatives

| ID | Finding | References |
|---|---|---|
| E1 | No OBS plugin that embeds projectM or MilkDrop was found. Users have asked for one. | [Forum request](https://obsproject.com/forum/threads/milkdrop-or-similar-as-plugin.108106/) · [projectM org](https://github.com/projectM-visualizer) |
| E2 | Waveform (GPL-3.0) is a mature audio-reactive OBS source that uses the audio-capture-callback pattern; read it as prior art for the AudioTap and properties. | [phandasm/waveform](https://github.com/phandasm/waveform) |
| E3 | Routes from outside the process (Spout2, NDI/DistroAV, Syphon, window capture) are fallbacks for DAW users and aren't used here. | [obs-spout2-plugin](https://github.com/Off-World-Live/obs-spout2-plugin) · [DistroAV](https://obsproject.com/forum/resources/distroav-network-audio-video-in-obs-studio-using-ndi-technology.528/) |

## Open questions (answer them with bench evidence, then update the chapter that depends on them)

1. Where the preset-load time goes on the reference GPU: transpile, driver compile, textures or eval (M2). It decides whether the [04 §8](04-smooth-playback.md) extras are worth doing.
2. Whether compiling on one context slows rendering on another in the same process (T22).
3. Whether the audio-capture timestamps include the source's sync offset (T15).
4. Whether `OBS_SOURCE_SRGB` plus our upload format gives correct colour on D3D11 and GL (T25).
5. The per-machine plugin path for the OBS version being targeted (M0).
6. Whether upstream projectM has tagged 4.2 (M0, D9a). **Checked 21 Dec 2026: no.** The latest release is v4.1.8. v4.1.8 is older than our pin and lacks API we need. D9a: the pin moved to master `569b46e`.
