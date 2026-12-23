# release-ci
State: working
Updated: 2026-12-23   Branch: overnight2/release-ci   Last commit: b6e27e7 (compiles: yes, ctest: 500/500 RelWithDebInfo/default config)
Next action: watch release run 51259378495; on failure read `gh run view 51259378495 --log-failed | tail -n 80`; then Debug build
## Steps
- [x] ship projectm and projectm-eval sources  - [x] T70/T71 runner job  - [x] pin actions  - [x] local ctest  - [ ] CI dry run  - [ ] Debug ctest
