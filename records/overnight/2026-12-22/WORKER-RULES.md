# Rules for every overnight worker

These add to CLAUDE.md. Your prompt replaces its "read these before starting" list: read only what the prompt names. `records/progress.md` is over 110 KB, so open only the part you were pointed to.

## Where you work
- Work only in your own worktree. Use absolute paths. Never edit the main checkout, except your status file.
- **Never start OBS, `mdo-bench` storms or a soak.** Only the orchestrator does, when no worker is running. Write the exact command in your status file instead. Builds and `ctest` are fine.
- Never stage into `hosts/`, change `D:\Dev\Hobby\MilkDAWp2`, install software on this PC, or download anything to it.
- **Pushing:** only if your prompt says you may use CI, and only your own branch: `git push origin overnight2/<id>`. Never push `main`, `overnight2/main` or a tag, never force-push, never publish a release.
- The user works with MilkDOBS for real. Saved settings, names and file formats must keep loading, and nothing may touch `%ProgramData%\obs-studio` or `%APPDATA%\obs-studio` on this PC.
- Do not edit `records/progress.md`, `STATE.md` or `docs/01-product.md`. Put decisions and doc changes that belong there in your status file; the orchestrator applies them.

## Finding code
The jCodemunch index of the main checkout is old. Run `index_folder` once on your worktree with `use_ai_summaries: false`, and use that index.

## Build and test
`pwsh -File D:\Dev\Hobby\MilkDOBS\records\overnight\2026-12-21\build.ps1 -Tree <your worktree>`

It configures, builds and runs `ctest`. Add `-Config Debug` once before you finish.

**CI, if your prompt allows it:** make it pass here first where you can. Then push, find the run with `gh run list --branch overnight2/<id>`, and wait with `gh run watch <run id> --exit-status` in the background instead of polling. Read only failures: `gh run view <run id> --log-failed | tail -n 80`. Stop after 8 rounds and return `partial`.

## Progress: assume you can be cut off at any moment
Update your status file **when you start, after every step, before any command that may take over 2 minutes, and when you finish**. Right after each step that compiles, commit on your branch (`wip(<id>): ...`). Never leave more than one step uncommitted. If you must commit something that does not compile, say so in the message.

Rewrite the status file each time, under 60 lines:

```text
# <id>
State: working | ready | partial | blocked
Updated: <date and time>   Branch: overnight2/<id>   Last commit: <hash> (compiles: yes/no, ctest: n/n)
Next action: <the exact next step, file and function, so a stranger can continue>
## Steps
- [x] ...   - [ ] ...
## Commands run and results
## Host tests for the orchestrator (exact command, duration, pass rule)
## Decisions and doc changes to apply
## Not done or not verified
```

## Finish
- "Implemented" is not "qualified". Say what no one has seen running.
- If you are blocked, or the same failure survives three different attempts, commit, write down what you tried, and return `partial` or `blocked`. No one can answer questions tonight.
- End commit messages with the attribution line from your system prompt.
