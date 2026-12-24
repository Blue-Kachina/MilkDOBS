# 09 · Rendering, interop, build and packaging

[Start](../README.md) / [Smooth playback](04-smooth-playback.md) / [Porting map](03-porting-map.md) / [References G1–G6, P1–P8](13-evidence.md)

## GL contexts for each OS

| OS | Deck context | Notes |
|---|---|---|
| Windows | WGL 3.3 core on a hidden `WS_POPUP` window, one window per context. Ported from MilkDAWp2's `OffscreenGLContext`. Created with `wglCreateContextAttribsARB(hdc, rootContext, attribs)`. | `obs64.exe` exports `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance` [O10], so on hybrid laptops our in-process GL runs on the dGPU like OBS's D3D11. **`mdo-probe` checks it** by comparing `GL_RENDERER` with OBS's adapter (DXGI LUID from `gs_get_device_obj`). |
| Linux | EGL, surfaceless (`EGL_KHR_surfaceless_context`), GL 3.3 core, in one share group | OBS itself uses EGL on X11 and Wayland. Flatpak: GL comes from the runtime's GL extension, so test inside the Flatpak (T72). |
| macOS | CGL 3.2 core with a share group | **New work:** MilkDAWp2's macOS context is a stub ("not implemented on this platform yet"). The CGL calls are deprecated by Apple but still present; there is no Mac on the reference bench, so this is CI-built and tested by the community until qualified. |

**GL loading.** No glad: `GlApi` looks each function up itself, one way per OS (`wglGetProcAddress`, `eglGetProcAddress`, `dlsym`), loaded per context. On Linux the engine uses the session's EGL display first and Mesa's surfaceless platform second, and never calls `eglTerminate` (OBS shares the display). macOS needs 13.3 or later, and Apple's OpenGL reports no GPU clock, so GPU frame time is -1 (not measured) there.

**projectM** gets its own loader through `projectm_create_with_opengl_load_proc`, which is 4.2 API.

## Frame delivery

### Path R: readback (everywhere, M3)

- The deck renders into one of 3 `GlFrameTarget`s.
- It calls `glReadPixels` into one of 2 PBOs and fences.
- The next frame maps the earlier PBO, once its fence has signalled (no waiting).
- It copies into the `FrameReadbackExchange` mailbox, which is RGBA8 with the bottom row first. **OBS's graphics thread uploads with `gs_texture_set_image(tex, data, linesize, /*invert=*/true)`** [O7].
- **Cost:** about 8.3 MB per 1080p frame per visible deck. During a blend both decks are read back. Budget check: T21.

### Path W: Windows zero-copy (M7, required for R3)

Selected with `delivery_path = zero_copy`; readback is the default until T21 passes. No frame goes through main memory, but the GPU copies it three times (blit, publish, take).

1. **OBS's side makes the textures** (the source's worker, inside the graphics context): for each deck, one `gs_texture_create(w, h, GS_RGBA, 1, NULL, GS_SHARED_KM_TEX)` for each slot of the deck's `FrameMailbox` (`slotCountFor`: 3, or slack + 4). libobs locks a new keyed-mutex texture for itself, so it is released once with `gs_texture_release_sync(tex, 0)`. Then `gs_texture_get_shared_handle`.
2. **The deck thread opens them** (`engine/InteropPublisher`) on its **own** D3D11 device on the **same adapter**, matched by LUID (GL's own LUID is checked too, when the driver tells it).
   - The handles are legacy ones: `OpenSharedResource`.
   - It also makes 3 private D3D11 textures and registers those with GL: `wglDXOpenDeviceNV(ourDevice)`, `wglDXRegisterObjectNV(dev, d3dTex, glTex, GL_TEXTURE_2D, WGL_ACCESS_WRITE_DISCARD_NV)` [G2].
3. **Each frame, on the deck thread:** lock the next private texture (`wglDXLockObjectsNV`), blit into it upside down (D3D11 has the top row first), unlock, fence. **One iteration later**, once the fence has signalled, as in Path R:
   1. acquire the keyed mutex of the mailbox's write slot (key 0, 0 ms);
   2. `CopyResource` from the private texture;
   3. release the mutex (key 0) and commit the slot number to the mailbox.
4. **On OBS's graphics thread,** `video_tick` takes the slot number from the mailbox. `video_render`, once for each frame: `gs_texture_acquire_sync(tex, 0, 0)`, `gs_copy_texture` into the deck's own picture, `gs_texture_release_sync(tex, 0)`. If the texture is locked, the last picture stays and a repeat is counted.
5. **Fallback.** If anything fails (no extension, a different adapter, a failed registration, a lost device, or 8 locked textures in a row on either side), the deck goes back to Path R by itself, for good. Status is `InteropFallback` with the reason, logged once. A failure while running loses the 2 or 3 frames in flight.

**Why it is built like this:**
- **The mailbox decides who owns a slot,** so the mutex is never contended; it only orders the two devices' GPU work. That is why both sides use key 0: with keys 0 and 1, a frame that OBS skipped would leave its slot locked to the deck.
- **A frame is published only when the GPU has finished it.** Published earlier, OBS's GPU work would wait behind a heavy preset.
- **The private texture** exists because the slot is only known at publish time, and because the device that releases the mutex must be the one that wrote the texture: GL's work is not in the order of that device's commands.
- **OBS draws a copy,** so the last good picture survives a locked texture, and the mutex is taken once a frame however often the source is drawn.

**Measured, 22 Dec 2026** (an engine-level timing on the reference machine, 1080p, a trivial picture, not in OBS, other builds possibly running): the picture is byte-identical to readback. The deck's publish step takes about 80 µs p50 instead of 580–700 µs. OBS's take costs 100–140 µs p50 and 0.3–0.7 ms p99 of CPU time, nearly all of it in the two mutex calls (acquire alone: 53–89 µs p50). **T21's p99 budget of 0.1 ms is therefore at risk with any keyed mutex.**

**Keep in mind:**
- On NVIDIA, WGL_NV_DX_interop2 is mature. AMD and Intel support it on current drivers. T24 checks each vendor that's available.
- An ANGLE-based path is the documented alternative if interop proves unreliable ([01](01-product.md), [13](13-evidence.md) G4).

### Path L: Linux zero-copy (M8)

- Export the deck's output texture as a dmabuf (`EGL_MESA_image_dma_buf_export`).
- Import it in OBS with `gs_texture_create_from_dmabuf` (27.0+) [O7].
- Synchronise with an `EGL_ANDROID_native_fence_sync` fence where it's available; otherwise fall back to Path R.
- This needs OBS running on EGL with the same GPU.

### Path M: macOS zero-copy (M9)

- Render into an IOSurface-backed texture (`CGLTexImageIOSurface2D`, `GL_TEXTURE_RECTANGLE`).
- Import with `gs_texture_create_from_iosurface` [O7].
- With OBS's Metal renderer (experimental since 32.0 [G5]), IOSurface import is the expected route. Not tested; label it so.

## OBS sources as preset textures (M7)

- `texture_source_uuid` names any OBS video source.
- **Each frame on the graphics thread** (only while a deck's preset actually samples `sampler_camera`, `sampler_video` or `sampler_subject`, which the deck reports after loading):
  1. render the source into a `gs_texrender` at the texture size (default 512×512, up to 1024);
  2. copy it to a `gs_stagesurface`, and map the one from the previous frame (asynchronous, one frame of latency);
  3. publish into the deck's upload mailbox.
- **On the deck thread:** upload into a GL texture shared with the root. projectM sees it through the texture-load callback as a texture that it **doesn't own**, with the **top row first** (flip it, per ADR-0015).
- **Later:** the reverse of Path W (D3D shared texture → `wglDXRegisterObjectNV` for reading) removes the readback.
- **Report** the source in `enum_active_sources`, so OBS keeps it active while it is in use.

### The subject (D57)

`sampler_subject` is the same texture; naming it asks for the subject in the alpha.
- **The source's own transparency comes first.** The capture starts from nothing, not from opaque black, so what a background-removal or chroma-key filter took away has alpha 0. Red, green and blue are what they were, as over black.
- **An opaque picture gets a guess** (`core::SubjectMatte`), made on the deck's thread, and only when the loaded preset names `sampler_subject`: the minimum barrier distance from the top and side edges on 128 x 128 cells, the largest shape kept, blended over about two pictures. It keeps no image of the empty room, so a subject may sit still. **Measured:** 0.86 ms a picture (Release, this machine).
- **Another MilkDOBS as the source (D58):** `TextureInput` recognises it by its source ID, and the deck uses `SubjectMatte::fromLight`: alpha 0 up to a brightness of 10 of 255, 1 from 90 on, never more than the picture's own. A hidden source renders all the same.
- **Its limits:** a busy background, or skin and clothes close to the wall's colour. It is not a person detector.
- Tests: `SubjectMatteTests`, `DeckTests` (`[subject]`, and `[originals]`: every shader of ours compiles); in OBS: `subject-alpha.ps1` and `chain.ps1`.
- To look at such a preset without a camera: `mdo-bench --mode shots --solo-preset <file> --input performer|cutout --film-step 24`, which draws a dancing figure. `--input <film>` plays a file of raw 512 x 512 RGBA pictures, 30 a second, and `--input light:<film>` plays it as the picture of another MilkDOBS.
- **Names a preset's shaders must not use:** `lum`, `mid`, `bass`, `treb`, `vol`, `rad`, `ang`, and `uv` as the name of a function's parameter. MilkDrop defines them, and a clash makes projectM draw a stock shader instead.

## projectM

**Version.**
- The overlay port in `vcpkg-overlays/projectm/`: upstream master `569b46e305eeb7c4c23ba09cd24a471c1e940d90` (4.2 API) plus `0001-set-preset-variable.patch`. It began as a copy of MilkDAWp2's, which stays at `1e7ef78`.
- **Build it with its own `--x-install-root`, `--x-packages-root` and `--x-buildtrees-root`.** `C:\vcpkg\packages` holds MilkDAWp2's DLL. The one in use here is `hosts/projectm/569b46e/` (git-ignored).
- To move the pin, compare the pictures first: `tools/projectm-compare/`.
- **Before M0 ends,** check upstream for a 4.2 release tag. If there is one, evaluate moving to it with the patch rebased, and record the decision as D9a. **Checked:** there is none. D9a says where the pin went instead.

**Symbols we need.** Load the library at run time with `DynLib` and fail with a clear status if any of these are missing:
- `projectm_create_with_opengl_load_proc`
- `projectm_opengl_render_frame_fbo`
- `projectm_set_frame_time`
- `projectm_opengl_burn_texture`
- `projectm_set_texture_load_event_callback`
- `projectm_set_preset_variable` (patch)
- `projectm_load_preset_data`
- `projectm_pcm_add_float`
- the log callback
- the size and setting setters used by MilkDAWp2's `ProjectMLibrary`

`tools/mdo-probe` holds the checked list: 26 functions. **Measured (M1 session):** `projectm_texture_load_data` is a struct, not an export, so it is not in the list. The MilkDAWp2 `build-release-win` DLL (4 Oct) predates the patch and lacks `projectm_set_preset_variable`; the vcpkg package `C:\vcpkg\packages\projectm_x64-windows-dynamic` (5 Oct) has all 26.

**Staging (Windows).**
- Put `projectM-4.dll` and its own dependencies (for example `projectM-eval`, if it is built dynamic) next to `milkdobs.dll`.
- Load with `LoadLibraryExW(fullPath, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)`.
- **Never link projectM at build time.** MilkDAWp2's REAPER/Cubase failure was a build-time projectM link pulling in another plugin's zlib/libpng [P1].
- `dumpbin /dependents` on every staged DLL must show only system DLLs and each other (T71).

**Logging.** projectM's log callback is per thread, so each deck installs it. Messages go to OBS's `blog` from a queue drained on the Director thread, never from inside the deck's frame.

## Repository layout

```text
CMakeLists.txt, CMakePresets.json, buildspec.json      # from obs-plugintemplate, adapted
cmake/                                                  # template helpers + FetchCatch2, Warnings, BundledContent
vcpkg-overlays/projectm/                                # copied port + patches (headers + DLLs only)
core/      include/milkdobs/core, src, tests             # milkdobs_core (Catch2)
engine/    include/milkdobs/engine, src, tests           # milkdobs_engine (Catch2, headless GL tests opt-in)
obs/       src (module, source, tap, compositor, hotkeys, websocket, docks), data/ (effects, locale, presets)
tools/     mdo-bench, mdo-probe, mdw-convert
third_party/ obs-websocket-api.h (+licence), glad (generated)
docs/  records/                                         # this kit
```

## Toolchain and CI

**Windows reference.** Visual Studio 2022 (MSVC 14.4x), CMake 3.28+, Ninja, the template's `windows-x64` preset.
- vcpkg is used **only** to build the projectM DLLs and headers, with the overlay port and a dynamic triplet.
- Record exact versions in progress at M0.

**OBS SDK.** Use the template's `buildspec.json`: obs-studio 31.1.1 plus obs-deps and Qt6, as of the review [O12]. That is the minimum supported OBS, on every OS (the module loads only in that OBS or newer; Ubuntu 24.04's own OBS 30 is too old). Enable `ENABLE_FRONTEND_API` and `ENABLE_QT`.

**Test hosts.** Portable OBS zips for 33.0.3 and 33.1.0-beta1, unpacked into an ignored `hosts/` folder with `portable_mode.txt`. Install the plugin by copying it into that portable tree only.

**CI (GitHub Actions).**
- windows-2022, ubuntu-24.04 and macos-15 (GitHub no longer offers macos-14): build, then core and engine tests. Linux and macOS also build and package the module; Linux loads it in OBS 32.2.0 under Xvfb (`packaging/linux/smoke-test.sh`). Off Windows the picture is readback only; the Wayland surface needs a private Qt header below Qt 6.9.
- Headless GL tests run on Linux with Mesa llvmpipe (EGL surfaceless), which proves correctness, not performance.
- Packaging jobs run on tags, which the user creates.
- **The release workflow gets a dry-run mode, and it is run before every tag.** In MilkDAWp2, a green main CI did not mean the release would pass.

**Local Linux.** Reproduce the Linux CI in Docker Desktop with the CI image. The WSL apt toolchain is too old (lesson from MilkDAWp2).

## Packaging

- **The build must be of the tree that packages it, and up to date.** The DLL comes from the build folder, the locale and effects from the source tree. `New-Package.ps1` stops when the CMake cache names another tree, or when a Ninja dry run has something to do. Package a worktree with the script in that worktree.

| OS | Format | Install location |
|---|---|---|
| Windows | Inno Setup installer plus a zip. Signed when signing is set up (copy the SignPath knowledge from MilkDAWp2). | `%ProgramData%\obs-studio\plugins\milkdobs\{milkdobs.dll,projectM-4.dll,data}`, the per-machine plugin path in current OBS. Check it at M0 against the OBS version in use, and fall back to the documented folder for that version. |
| Linux | Flatpak extension `com.obsproject.Studio.Plugin.MilkDOBS`, plus a tarball for `~/.config/obs-studio/plugins/milkdobs/{bin/64bit,data}` (needs glibc 2.38 and GLIBCXX 3.4.32, as Ubuntu 24.04) | — |
| macOS | `.plugin` bundle in a signed and notarized `.pkg`. **So far:** an ad-hoc signed zip, arm64 only, with projectM in `Contents/Frameworks`; never loaded in OBS. | `~/Library/Application Support/obs-studio/plugins/` |

**Bundled data:**
- `effects/milkdobs_compose.effect`, `effects/milkdobs_status.effect`;
- `locale/`;
- `textures/` (the MilkDrop texture pack).

**The presets (Windows, D50).** "Cream of the CrOBS" is not in the plugin's folder. The installer offers it, ticked, and asks for a folder; the release has it as a zip too.
- `New-PresetPack.ps1` fetches the original pack and the textures at pinned commits, checks their SHA-256 and converts the presets with `mdo-convert`. 67 that projectM cannot load are left out. It adds the pack's licence and README, and `presets/MilkDOBS Originals/`. 9,783 presets; they add about 5 MB to the installer.
- The default folder is `%ProgramData%\MilkDOBS\Presets`. A folder of more than 61 characters is refused, because the longest path inside the pack is 197 and Windows programs stop at 259.
- The installer writes the folder to `data\presets-folder.txt`; new sources start with it.
- Uninstalling removes only the files it installed. An upgrade without the presets leaves the earlier ones and the note.
- Silent installs: `/MERGETASKS="!presets"`, or `/PresetsDir="<folder>"`.

## Licensing (decide at M0, D10)

| Component | Licence | How it's handled |
|---|---|---|
| MilkDOBS (ported code) | AGPL-3.0-or-later (MilkDAWp2's), or the user relicenses it as GPL-3.0-or-later | Has to be GPL-compatible to link libobs (GPL-2.0-or-later) [O13] |
| libobs, obs-frontend-api | GPL-2.0-or-later | Linked |
| obs-websocket-api.h | GPL-2.0-or-later | Header copied in |
| Qt 6 | LGPL-3.0 (provided by OBS) | Dynamic, from OBS |
| projectM, projectm-eval | LGPL-2.1 | A separate DLL loaded at run time; replaceable by the user. Ship the patch and source offer. |
| glad output | MIT / Apache-2.0 / public domain (generator output) | Generated |
| Catch2 | BSL-1.0 | Tests only |
| Cream of the Crop presets, MilkDrop textures | As recorded in MilkDAWp2's `THIRD_PARTY_NOTICES.md` | Copy the notices verbatim |
