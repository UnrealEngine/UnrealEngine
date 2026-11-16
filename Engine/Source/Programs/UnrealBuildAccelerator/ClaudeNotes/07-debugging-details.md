# Debugging details — symptom catalog and recipes

Use this doc when [`00-debugging.md`](00-debugging.md)'s ladder has named
the layer but you need to know what to look for, or you need a concrete
recipe. Three parts:

- **Part A** — finding the logs.
- **Part B** — recipes.
- **Part C** — symptom catalog. Find your symptom, follow the link.

## Part A — finding the logs

- Per-process logs are only written by a binary built with debug logging
  (a Debug build by default); otherwise the host warns once that log
  files are disabled. UbaCli also needs `-log`.
- They go in `<session>/log/`. Naming differs by driver; read
  `GenerateNameForProcess` (UbaNinja, UBT) or UbaCli's log setup rather
  than guessing a pattern, and match on process id or description.
- A session without a unique id reuses its directory on the next run,
  so copy the logs you need before rerunning.
- The build may load UBA from a deployed copy rather than
  `Engine/Binaries/`; check which one before trusting a log.

## Part B — recipes

### 1. Extract the failing process's command line

The top of the per-process log has the command line and the rest of the
start info. Compare all of it when diffing two runs of the same command.

### 2. `/proc/<pid>` snapshot of a stuck child

```bash
cat /proc/<pid>/stack    # kernel stack: which syscall it is stuck in
cat /proc/<pid>/status   # state, signal masks, parent pid
cat /proc/<pid>/syscall  # current syscall and args
tail -50 <per-process log>
```

Use this whenever the build hangs on teardown or a process stops making
progress. Do not extend the wait, see
[`04-process-lifecycle.md`](04-process-lifecycle.md) §2.

### 3. Walk to the leaf descendant of a stuck process

Remote helpers can go away at any time, so go straight to the leaf
instead of inspecting each parent shell, then attach a debugger:

```bash
pid=<top-of-tree>
while next=$(ps --ppid $pid -o pid= | tr -d ' '); [ -n "$next" ]; do pid=$next; done
lldb -b -p $pid
```

Adapt the loop if a process has several children.

### 4. Get the real fault behind a crash

By default the crash handler reports the callstack to the host and the
process exits without a core. `AddExceptionHandler` reads env switches
that give a core with the original signal or a breadcrumb file instead.
For a core, also check that `ulimit -c` reaches detoured children
(`/proc/<pid>/limits`) and what `/proc/sys/kernel/core_pattern` says.

### 5. Diff per-process logs (failing build against passing UbaCli)

```bash
diff -u <passing-ubacli-log> <failing-build-log> | head -200
```

The first divergence is the bug. For logs with heavy RPC traffic, it can
help to summarise RPCs per type first with a small throwaway script in
your scratch folder.

## Part C — symptom catalog

One entry per symptom family: **what it looks like**, **first check**,
**most likely cause**, **if that's not it**.

If you debug a symptom that isn't in this list, add it when you are done.
The catalog is the value.

### dirfd-relative call escapes to the kernel

- **Looks like:** `(NODETOUR)` on a dirfd-relative call in a local log,
  or a `not in g_fileHandles` assert on a remote run; the build works
  locally and fails remotely.
- **Most likely cause:** the dirfd was never registered
  ([`03-detour-invariants.md`](03-detour-invariants.md) §1).
- **If that's not it:** it was registered with a relative path.

### Exit 9666

The host sets this itself so the outside can retry without UBA, and
logs the reason on the error line next to it. Read that line first.

- **Killed by a signal:** get the real fault (Recipe B-4). Cores in
  `libUbaDetours.so` PLT entries mean `-Wl,-z,now` was lost
  ([`03-detour-invariants.md`](03-detour-invariants.md) §2).
- **Exited before the detour handshake:** exec failed before UBA loaded
  (missing binary, wrong arch, `ETXTBSY`, bad interpreter).
- **No exit message:** the process went away without saying goodbye.
  Look at where its per-process log stops.

### `mmap … = -1 ENODEV`

- **Looks like:** Go tools fail with errors like `could not import fmt
  (no such device)`.
- **First check:** recent edits to `DetoursStatic/UbaStaticStub.S`.
- **Most likely cause:** the bridge clobbered R8 or R9
  ([`03-detour-invariants.md`](03-detour-invariants.md) §4).

### `runtime: stack split at bad time`

- **Looks like:** Go runtime panic from `sysmon` → `netpoll`, no SIGABRT,
  at random in Go tools under the stub.
- **First check:** XMM15 on bridge return, and the bridge's RSP handling.
- **Most likely cause:** Go's ABI needs XMM15 zero at call boundaries. A
  bridge path that calls into C must zero it before returning to Go.

### `bash` exit 127 from a detoured process

- **Static binaries only:** the host could not find
  `UbaStaticStub.bin`, so patching the static binary failed and exec
  reported `ENOENT`.
- **Log artefact:** after a failed exec, the child's log can contain
  lines from the parent.

### `ETXTBSY` at build start

- **Looks like:** UbaNinja or the build driver fails at startup with
  `ETXTBSY` when opening a binary.
- **First check:** `pgrep -af <tool>` for processes left over from an
  earlier build that was killed.
- **Most likely cause:** orphaned descendants of the earlier build still
  hold the file open. Killing the driver does not kill them.

### Build hangs during scheduling (no error logged)

- **Looks like:** processes stop progressing; no exit, no error.
- **First check:** walk to the leaf (Recipe B-3) and capture
  `/proc/<pid>/stack` (Recipe B-2).
- **Most likely cause:** a process stuck in a syscall or RPC.
- **If that's not it:** it may just be the slow tail of the build. Check
  that the stuck processes are really idle before treating it as a hang.

### Build hangs on teardown

- **Looks like:** `Session::CancelAllProcessesAndWait` does not return;
  children are stuck.
- **First check:** Recipe B-2 on the pids still running.
- **Most likely cause:** a deadlock
  ([`04-process-lifecycle.md`](04-process-lifecycle.md) §2).
- **Never:** extend the wait or add a fallback `SIGKILL`.

### Directory table parse SIGSEGV / root-alias corruption

- **Looks like:** SIGSEGV while parsing the directory table; a corrupt
  table walk; reproduces only at large scale.
- **First check:** does any code path write `latestOffset = 0` for a
  non-root directory entry?
- **Most likely cause:** a root-alias write: an entry written with offset
  0, which the parser later reads as the root.
- **If that's not it:** a torn write on the host, where an entry is
  updated under two different locks.

### Output file truncated under load (passes standalone and in UbaCli)

- **Looks like:** a generator's output is short or missing entries;
  reruns pass; every UbaCli rung passes; only full-build parallelism
  triggers it.
- **First check:** does the failing run use remote helpers, and does the
  failing log resolve an input to a different path than the passing run?
- **Most likely cause:** partial directory-table visibility on the remote
  helper: one input resolves to the physical path (which the helper does
  not have), another to the CAS path.

### macOS crash with `__simple_bprintf` at the top of the stack

- **Looks like:** the Darwin crash report names `__simple_bprintf+<off>`
  at frame #0.
- **First check:** look further up for deep recursion, large stack
  locals, `alloca` or a small pthread stack.
- **Most likely cause:** a stack overflow earlier in the chain.
  `__simple_bprintf` is only where Darwin's guard-page fault path prints.
- **Don't:** audit logger format calls; the logger isn't the bug.

### Everything looks fine but `/tmp` has millions of files

- **Looks like:** UBA operations hang for no clear reason; any
  `open("/tmp/...")` is slow.
- **First check:** `ls -f /tmp | wc -l`.
- **Most likely cause:** per-process diagnostic files left in `/tmp` by
  an earlier diagnostic run.
- **Fix:** clean `/tmp`, and do not write per-process diagnostic files
  there.

### "My fix didn't fire" in a Go or other static binary

- **Looks like:** LD_PRELOAD-detoured binaries show the new behaviour;
  static binaries do not.
- **Most likely cause:** the stub blob is stale
  ([`02-build-and-deploy.md`](02-build-and-deploy.md)).

### Signal exit (128–192) but the per-process log just stops

- **Looks like:** the process exits with a signal code; its log ends
  mid-syscall; no signal-handler output.
- **Most likely cause:** the crash is real but nothing recorded it.
  Recipe B-4, then [`05-workflow.md`](05-workflow.md) step 6.

### Expected child has no per-process log file

- **Looks like:** the parent's log shows it spawning a child, but there
  is no log for that child.
- **Rule out first:** logging is on for this run (Part A).
- **First check:** which spawn call the parent used (`clone`, `clone3`,
  `vfork`, `posix_spawn`, `execveat`, Windows `CreateProcess*`).
- **Most likely cause:** a detour gap. That spawn variant is not hooked,
  or the wrapper does not fire on that path, in one of the two detour
  paths.
- **Never:** treat it as "the log got lost". A missing log is always a
  real bug.
