# Third-party notices

MilkDOBS is licensed under GPL-3.0-or-later ([LICENSES/GPL-3.0-or-later.txt](LICENSES/GPL-3.0-or-later.txt);
in a package, `data/licenses/`). Parts of it are ported from MilkDAWp2, by the same author; each ported file
says so in its header.

## Shipped in the Windows package

| Component | Licence | How it is used | Source and notice |
|---|---|---|---|
| [projectM 4](https://github.com/projectM-visualizer/projectm), pre-release 4.2.0, **modified** | LGPL-2.1 | `projectM-4.dll`, loaded at run time and never linked at build time. You may replace it with your own build that has the same patch. | Upstream commit `569b46e305eeb7c4c23ba09cd24a471c1e940d90` plus `0001-set-preset-variable.patch`, which adds `projectm_set_preset_variable`. Patch and build recipe: `data/licenses/projectm-source/`. Licence text: `data/licenses/projectm-copyright.txt`. |
| [projectm-eval](https://github.com/projectM-visualizer/projectm-eval) | MIT | Compiled into `projectM-4.dll` | `data/licenses/projectm-eval-copyright.txt` |
| [GLM](https://github.com/g-truc/glm) | MIT (or Happy Bunny) | Headers compiled into `projectM-4.dll` | `data/licenses/glm-copyright.txt` |
| hlslparser, SOIL2 / stb_image, glad (all vendored by projectM) | MIT, MIT-0, Apache-2.0, public domain | Compiled into `projectM-4.dll` | Described in `data/licenses/projectm-copyright.txt`; full texts are in projectM's source at the commit above |
| [obs-websocket](https://github.com/obsproject/obs-websocket) API header | GPL-2.0-or-later | Compiled into `milkdobs.dll` (`third_party/obs-websocket/PROVENANCE.md`) | The licence is in the header's own notice |

## Used, not shipped

| Component | Licence | How it is used |
|---|---|---|
| [libobs and obs-frontend-api](https://github.com/obsproject/obs-studio) | GPL-2.0-or-later | Linked; provided by the OBS that loads the plugin |
| [Qt 6](https://www.qt.io) | LGPL-3.0 | Linked dynamically; provided by OBS |
| Microsoft Visual C++ runtime | Microsoft's redistributable licence | Required; OBS needs it too |
| [Catch2](https://github.com/catchorg/Catch2) | BSL-1.0 | Tests only |

## Presets and textures

The Windows installer offers "Cream of the CrOBS", and the release has it as a zip of its own. It is projectM's
["Cream of the Crop"](https://github.com/projectM-visualizer/presets-cream-of-the-crop) preset pack (9,795 MilkDrop
presets, curated and sorted by Jason Fletcher / ISOSCELES), at commit `0180df21f5e0bd39b9060cc5de420ed2f1f9e509`. The
pack's `LICENSE.md` says the presets were, in almost all cases, released without a specific licence: each author keeps
the copyright, and after two decades of free redistribution they are treated as public domain.

Each preset ships as a `.milkdobs`: the original's text byte for byte, plus lines that give it Macros (taking those
lines out gives the original back). The 67 that projectM cannot load are left out. The pack's own `LICENSE.md` and
`README.md` ship with it, unchanged.

The plugin has the [MilkDrop texture pack](https://github.com/projectM-visualizer/presets-milkdrop-texture-pack) that
those presets use (`data/textures/`), unchanged, at commit `6368812f27bc747b517218fbf89d21d59afce4d9`. Its README, which
ships too, states no licence; it holds the textures originally released with MilkDrop plus others common in presets.

If an author asks for a preset or a texture to be removed, we remove it, and we follow any removal upstream makes.

The folder "MilkDOBS Originals" in the pack holds 55 presets by the author of MilkDOBS, under GPL-3.0-or-later like the
rest of it.
