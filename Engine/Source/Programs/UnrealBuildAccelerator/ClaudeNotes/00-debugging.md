# Debugging UBA — start here

This is the entry doc for any debugging session. Read it before touching
code. It tells you how to narrow the repro and which rung of the UbaCli
ladder to start at. When a step gets stuck, drop into
[`07-debugging-details.md`](07-debugging-details.md) for the symptom
catalog and recipe reference. Deeper invariants live in
[`01-architecture.md`](01-architecture.md) –
[`05-workflow.md`](05-workflow.md).

## 1. Iteration discipline

- **Stop on first failure**, fix #1, restart. Don't enumerate failures.
- **No `sleep`, no `timeout`, no watcher loops.**
- **Every error is legit.** Flakes are load-dependent bugs, not noise.
- **The directory table is ground truth.** Filesystem fallback is a bug
  ([`01-architecture.md`](01-architecture.md)).

Full iteration loop in [`05-workflow.md`](05-workflow.md).

## 2. Narrow the repro — the UbaCli ladder

A failing edge can fail at many layers. Walk this ladder; **the first
rung that fails names the layer the bug lives in.** Don't change detour
code before you've located the bug to a rung.

1. **Find the failing edge's per-process log, then extract its command
   line** from the top of the log — see
   [`07-debugging-details.md`](07-debugging-details.md#part-a--finding-the-logs).
   Capture cwd and env too.

2. **Run the command raw (no UBA at all).** Same cwd and env, nothing
   from UBA loaded. If it fails here it's a
   build-side issue (missing input, broken script, environment) — not
   UBA. Escalate out.

3. **`UbaCli native <cmdline>`** — UbaCli without detouring. Confirms
   the wrapping / env setup is clean before adding detour complexity.
   If raw passes but `native` fails, the bug is in UbaCli's invocation
   surface, not in the detour.

4. **`UbaCli local <cmdline>`** — full detour, single-edge isolated
   session. Cheapest UBA repro. Most LD_PRELOAD, stub-blob and
   directory-table bugs reproduce here.

5. **`UbaCli agent <cmdline>`** — adds the agent worker process.
   Catches bugs that need the worker side of the wire (process
   lifecycle, RPC framing, slot tracking).

6. **`UbaCli remote -coordinator=Horde …`** — truly remote execution.
   Catches the bug class that only manifests when the agent's
   filesystem genuinely doesn't match the host's — the remote-execution
   invariant from [`01-architecture.md`](01-architecture.md).

Stop at the first failing rung. That rung is your bisection result;
fix lives there.

## 3. Use debug logs at every rung

- Always run UBA with per-process logs on (see
  [`07-debugging-details.md`](07-debugging-details.md#part-a--finding-the-logs)).
- **Every spawned process must have its own per-process log.** If you
  expected a child for a given parent and there is **no log file for
  it**, that is itself a diagnostic signal: the detour did NOT see
  that spawn. Most likely cause is a missing wrapper for the syscall
  the parent used (`clone` / `clone3` / `vfork` / `posix_spawn` /
  `execveat`, or Windows `CreateProcess*` variant), or the wrapper not
  firing in that code path. **Treat a missing log as a detour gap —
  not a "log got lost."** Track the spawn syscall from the parent's
  log and find the unhooked path.
- Each rung produces its own per-process log under `<session>/log/`.
  Read them. The first divergence from a passing rung is the bug.

## 4. No UbaCli repro? Diff logs.

If the failure only manifests in the full build (UbaCli local / agent /
remote all pass), the bug is multi-process / scheduling / load-dependent.
The next move is **a log diff, not a code change**:

- Get the per-process debug log from the failing real-build run.
- Get the per-process debug log from a passing UbaCli rung (whichever
  reproduces closest).
- Diff. The first syscall / RPC / file lookup that resolves differently
  is the bug location.

Bugs that pass every UbaCli rung and fail only under full build
parallelism are usually found this way: the diff names the RPC that
diverged.

## 5. When a step gets stuck

If a step doesn't reproduce, you've narrowed to a layer but don't know
what to look for (specific exit code, crash signature, hang pattern),
or you need a recipe (extract cmdline, walk to a stuck child,
`/proc/<pid>/stack`, verify stub deployment) — go to
[`07-debugging-details.md`](07-debugging-details.md). It has the
symptom catalog and the recipes.
