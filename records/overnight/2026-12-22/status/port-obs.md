# port-obs
State: working
Updated: 2026-12-23 00:50   Branch: overnight2/port-obs   Last commit: a636768 (base, nothing of mine yet)
Next action: Windows build check of the OsSupport split, commit; WSL syntax check; then packaging scripts and ci.yml.
## Steps
- [x] read rules, sources, docs  - [ ] portable adapter code  - [ ] CMake for 3 OSes  - [ ] packaging/linux, packaging/macos  - [ ] ci.yml  - [ ] smoke test
## Notes
- release-dryrun-1: the filter 'projectM-visualizer-projectm-*.tar.gz' also matches the dependency's
  'projectM-visualizer-projectm-eval-*.tar.gz'. It is a filter bug in release.yml, not a port change. Match the REF in
  vcpkg-overlays/projectm/portfile.cmake instead. release.yml belongs to release-ci; I do not edit it.
