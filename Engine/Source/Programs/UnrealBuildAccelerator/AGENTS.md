# UBA — Agent Guide

Instructions for coding agents (Claude Code, Codex, Copilot, Cursor, …)
working anywhere under `Engine/Source/Programs/UnrealBuildAccelerator/`.
`CLAUDE.md` imports this file, so there is one copy to maintain. Detailed
background lives in [`ClaudeNotes/`](ClaudeNotes/); this file is the rules
summary and the index. For building and running tests, see
[`README.md`](README.md).

## What UBA is

Unreal Build Accelerator is a distributed build cache and remote-execution
system. It detours filesystem and process calls in build tools, serves them
from a tracked **directory table** and storage over RPC, and runs processes
on local workers or remote agents. Hosts, agents, the cache service and the
detoured processes talk to each other over the network or shared memory.

On Linux, two detour paths exist and must stay in sync:

- **`Source/Detours/`** builds `libUbaDetours.so`, loaded with `LD_PRELOAD`
  into dynamically linked processes.
- **`DetoursStatic/`** builds `UbaStaticStub.bin`, a blob patched into
  statically linked and stripped binaries (Go tools, patched clang) that
  ignore `LD_PRELOAD`. UBT does not build it. The UBA binary build runs
  `DetoursStatic/Build.sh` and delivers the blob with the other UBA Linux
  binaries. Run the script yourself to test a change locally.

Shared logic lives in `Source/Detours/Private/PosixOS/UbaDetoursShared*`
and compiles into both.

## Design priorities

These apply to every change. Before you finish, re-read your diff against
each one and fix what does not hold.

1. **Keep code as simple as possible.** Add complexity only when it is
   absolutely necessary. Prefer the smallest change that solves the actual
   problem. No speculative abstractions, options or fallbacks.
2. **Keep code fast and memory efficient.** Avoid kernel calls, especially
   ones that do I/O. Do not add allocations, copies, locks or logging to hot
   paths. Use UBA's own containers and strings (`Vector`, `UnorderedMap`,
   `StringBuffer`, `TString`, … in `Source/Core/Public/`) rather than the
   standard library.
3. **Minimize chattiness between client and server.** UBA must stay fast
   over high-latency connections. Every round trip counts. Batch requests,
   send data with the first message instead of asking for it afterwards,
   and never add a request per file or per item where one request for all
   of them works.
4. **Some designs are deliberately "flawed".** Cases that in practice never
   happen are left unhandled so the common path stays fast. Do not "fix"
   them by adding checks, retries or fallbacks. If you think such a case
   matters, explain why and ask before adding code that can affect
   performance.
5. **Inherit the coding standard from the code.** Match the surrounding
   file: naming, formatting (tabs, see `.editorconfig`), comment style,
   error handling, and which helpers it uses. Do not reformat code you are
   not otherwise changing.
6. **Document only what the code cannot tell you.** Comments and notes
   are for intent, invariants and traps that are hard to see by reading
   the code. Do not restate what the code does, and do not copy file
   lists, flags, formats, call sites or log strings into prose; that goes
   stale. When in doubt, write no documentation.

## Hard rules

Each of these has cost multi-day debugging sessions when violated.

1. **Assume the kernel filesystem does not match the build's layout.** Any
   process can run on a remote agent with an unrelated filesystem. Code
   that works locally by leaning on the kernel fails remotely with no
   diagnostic. → [01-architecture.md](ClaudeNotes/01-architecture.md)
2. **The directory table is ground truth.** When it disagrees with disk,
   the bug is a missing table update, never a reason to fall back to disk.
   Do not add `stat` or other on-disk recovery.
   → [01-architecture.md](ClaudeNotes/01-architecture.md)
3. **Register every fd from a path-based open in `g_fileHandles`** with its
   absolute (FixPath'd) path, for reads and writes. Otherwise dirfd-relative
   calls (`openat`, `unlinkat`, `getdents64`, …) escape to the kernel.
   `(NODETOUR)` on a dirfd-relative call, or a `not in g_fileHandles`
   assert, is always a bug.
   → [03-detour-invariants.md](ClaudeNotes/03-detour-invariants.md)
4. **`Rpc_UpdateTables` must run after every wait that reaps a child**
   (`wait4`, `waitid`, `waitpid`, `wait3`, in both detour paths). If it is
   slow, make it cheaper; do not remove it. The `WNOHANG` gate in the
   `LD_PRELOAD` wrappers is deliberate.
   → [04-process-lifecycle.md](ClaudeNotes/04-process-lifecycle.md)
5. **Waiting for a child to exit must never time out.** A child stuck on
   cancel is a deadlock to diagnose, not a timeout to add.
   → [04-process-lifecycle.md](ClaudeNotes/04-process-lifecycle.md)
6. **`libUbaDetours.so` must link with `-Wl,-z,now`, and its crash
   handlers must keep the nested-fault guard.** The handlers report the
   callstack to the host, which is not async-signal-safe by design; lazy
   binding or a nested fault would turn the original crash into a second
   crash or a deadlock in the handler, hidden behind exit code 9666.
   → [03-detour-invariants.md](ClaudeNotes/03-detour-invariants.md)
7. **No GOT loads in stub code.** The extracted stub blob does not
   contain `.got`, so `__attribute__((weak))` and anything else that emits a GOT
   load silently reads zero.
   → [03-detour-invariants.md](ClaudeNotes/03-detour-invariants.md)
8. **`~ProcessImpl` must not zero its children's `m_parentProcess`.** Fix
   lifetime problems upstream instead.
   → [04-process-lifecycle.md](ClaudeNotes/04-process-lifecycle.md)
9. **The stub bridge's handled flag goes in R11, never R8 or R9.** R8 and
   R9 are syscall arguments; clobbering them corrupts `mmap` with an fd
   (`mmap … = -1 ENODEV`).
   → [03-detour-invariants.md](ClaudeNotes/03-detour-invariants.md)
10. **Bump the version when you change a format.** Network messages:
    `Source/Common/Public/UbaNetwork.h`. Detour ↔ host messages:
    `ProcessMessageVersion` in `Source/Core/Public/UbaProtocol.h`. Trace
    format: `Source/Common/Public/UbaTrace.h`. Rebuild both sides of the
    wire.
11. **Visualizer hover tooltips must never flip above the pointer.**
    Unpinned previews, loading placeholders and cursor tooltips must fit
    below the hover point, shortened or hidden if needed. Only pinned cards
    may reposition upward. Keep
    `Source/Visualizer/Tests/UbaTestVisualizerTooltipPlacement.cpp`
    covering this.

## Building and testing

[`README.md`](README.md) covers targets, deploy scripts and running
`UbaTest`. The stub blob traps are in
[02-build-and-deploy.md](ClaudeNotes/02-build-and-deploy.md). Forgetting
`DetoursStatic/Build.sh` is the most common reason a fix "isn't firing":
the `LD_PRELOAD` path picks it up, statically linked binaries still run
the old code.

Tests live in `Source/Test/` (and `Source/Visualizer/Tests/`). Add or
update a test with a behaviour change when the code can be tested.

## How we work

- **Repro before guessing.** Stop on the first failure, extract that
  process's command line, run it without UBA, then under `UbaCli local`.
  The difference tells you which layer is at fault.
  → [05-workflow.md](ClaudeNotes/05-workflow.md),
  [00-debugging.md](ClaudeNotes/00-debugging.md)
- **Fix the cause, not the symptom.** No timeouts, retries, sleeps or
  fallbacks to make a failure go away.
- **No polling.** Wait for a build or test run to finish; do not write
  watcher loops.
- **Put throwaway files in your agent's scratch folder** at this folder's
  root (`Claude/`, `Codex/`, …), never under `Source/`. They are not
  submitted.

## Index of `ClaudeNotes/`

| File | Topic |
|---|---|
| [00-debugging.md](ClaudeNotes/00-debugging.md) | Debugging entry point: UbaCli ladder, missing log = detour gap, when to diff |
| [01-architecture.md](ClaudeNotes/01-architecture.md) | Remote-execution constraint; directory table as ground truth |
| [02-build-and-deploy.md](ClaudeNotes/02-build-and-deploy.md) | Stub blob rebuild trap; checking that a change landed |
| [03-detour-invariants.md](ClaudeNotes/03-detour-invariants.md) | Dirfd tracking; crash handlers; stub no-GOT; bridge registers; posix file mappings |
| [04-process-lifecycle.md](ClaudeNotes/04-process-lifecycle.md) | `Rpc_UpdateTables` after wait; parent pointers; no child-wait timeout |
| [05-workflow.md](ClaudeNotes/05-workflow.md) | Fix-one-error workflow |
| [07-debugging-details.md](ClaudeNotes/07-debugging-details.md) | Symptom catalog, recipes, artefact paths |

Notes follow design priority 6: they hold the why and the traps, and
point at code for the what. They are topical, not chronological. Update
them when an invariant changes, not every time a bug is fixed.
