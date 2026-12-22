# Rules for every overnight worker

These add to CLAUDE.md. Your prompt replaces its "read these before starting" list: read only what the prompt names. `records/progress.md` is about 70 KB, so open only the part you were pointed to.

## Where you work
- Work only in your own worktree. Use absolute paths. Never edit the main checkout, except your status file.
- **Never start OBS, `mdo-bench` storms or a soak.** Only the orchestrator does, when no worker is running. Write the exact command in your status file instead. Builds and `ctest` are fine.
- Never stage into `hosts/`, change `D:\Dev\Hobby\MilkDAWp2`, install software, download anything, or push.
- Do not edit `records/progress.md`, `STATE.md` or `docs/01-product.md`. Put decisions and doc changes that belong there in your status file; the orchestrator applies them.

## Build and test
`pwsh -File D:\Dev\Hobby\MilkDOBS\records\overnight\2026-12-21\build.ps1 -Tree <your worktree>`

It configures, builds and runs `ctest`. Add `-Config Debug` once before you finish.

## Progress: assume you can be cut off at any moment
Update your status file **when you start, after every step, before any command that may take over 2 minutes, and when you finish**. Right after each step that compiles, commit on your branch (`wip(<id>): ...`). Never leave more than one step uncommitted. If you must commit something that does not compile, say so in the message.

Rewrite the status file each time, under 60 lines:

```text
# <id>
State: working | ready | partial | blocked
Updated: <date and time>   Branch: overnight/<id>   Last commit: <hash> (compiles: yes/no, ctest: n/n)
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
