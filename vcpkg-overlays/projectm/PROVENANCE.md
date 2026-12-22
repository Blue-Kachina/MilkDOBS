# Provenance

Copied from MilkDAWp2 `vcpkg-overlays/projectm/` (last changed in MilkDAWp2 commit
`8b0b9e2be83fccca8cdaeef05b1e39df30c21557`; repository HEAD `9941b15ffc93bcaab75839d5eeeeb6eb13bdd71a`).
**Changed here on 21 December 2026:** the pin, the patch's context lines (the code it adds is the same) and the licence comment.

- Upstream: projectM master at `569b46e305eeb7c4c23ba09cd24a471c1e940d90` (16 December 2026, pre-release 4.2.0 API).
- Before: `1e7ef7803b69024d1e0656705670adda2ffac817` (still MilkDAWp2's pin). To go back, copy MilkDAWp2's folder again.
- Local patch: `0001-set-preset-variable.patch` (adds `projectm_set_preset_variable`).
- Licence of the port and patch: as in MilkDAWp2 (the library itself is LGPL-2.1).
- The built DLL is loaded at run time and never linked at build time (docs/09).

Why it moved: docs/01 D9a.
