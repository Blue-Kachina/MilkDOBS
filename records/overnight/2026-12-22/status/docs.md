# docs
State: ready
Updated: 2026-12-23   Branch: overnight2/docs   Last commit: 538f0d5 (docs only; not built, no ctest, as instructed)
Next action: none for the worker. Orchestrator: merge.
## Steps
- [x] README.md rewritten   - [x] docs/12-operations.md brought up to date   - [x] new docs/14-support-matrix.md   - [x] committed
## Commands run and results
- git commit only. No build, no ctest, no push, no CI. Links and claims checked by reading, not by a tool.
## Host tests for the orchestrator (exact command, duration, pass rule)
None.
## Decisions and doc changes to apply
- Files changed: README.md, docs/12-operations.md, docs/14-support-matrix.md. No CMake lines: no build or package file lists the docs.
- README no longer carries the starter-kit instructions or the "Decisions at a glance" table (docs/01 has the decisions).
- Not mine, seen: docs/06 and docs/11 T32 still name a "slip together" switch that does not exist.
## Not done or not verified
- The dock and library descriptions come from docs/06, the locale strings and progress.md; nobody clicked through them.
- Linux tarball install path is from docs/09 and port-obs; never tried on a real desktop.
