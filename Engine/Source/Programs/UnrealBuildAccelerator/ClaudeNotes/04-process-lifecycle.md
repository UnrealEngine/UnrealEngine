# Process lifecycle invariants

Rules for how UBA handles detoured child processes: waits, parent-child
relationships and teardown. Each one has cost a session when violated.

## 1. `Rpc_UpdateTables` after every wait that reaps a child

**The rule:** after a wait (`wait4`, `waitid`, `waitpid`, `wait3`) reaps
a child in a detoured process, `Rpc_UpdateTables` runs. Never remove it
to fix a hang or contention.

**Why:** without the refresh the process's view of the directory table
and file-mapping table is stale, so files a child just wrote do not
exist for the parent, and a long tail of "file does not exist" failures
comes back at once.

**How to apply:**

- If it is slow, make it cheaper.
- The LD_PRELOAD wrappers only call it when a child actually exited.
  That gate is deliberate: a `WNOHANG` poll that reaps nothing returns
  status 0, which reads as "exited", and every poll would send an RPC.
- In the static stub, `wait4` / `waitid` must use the bridge's
  trampoline-plus-post-hook dispatch (`handled=2`). Raw syscall with a
  synthesized return (`handled=1`) skips Go's `entersyscall` /
  `exitsyscall` and corrupts the Go runtime's thread state.

## 2. Waiting for a child to exit never times out

**The rule:** teardown waits (`Session::CancelAllProcessesAndWait` and
the like) never give up on, kill or abandon a child. They keep waiting
and log loudly.

**Why:** a child that ignores cancel has always been a real deadlock:
debug-log mutex reentry, a missed `Rpc_UpdateTables`, a leaked signal
mask, signal-handler reentry, an RPC stuck on `g_communicationLock`.
Timeouts and kill fallbacks hid each of those for weeks.

**How to apply:** when the build hangs on teardown, do not extend the
wait or add a `SIGKILL`. Capture `/proc/<pid>/stack`, `status`,
`syscall` and the tail of the per-process log for each stuck process,
and treat it as the next first error ([05-workflow.md](05-workflow.md)).
The same goes for a process that hangs during normal scheduling.

## 3. `~ProcessImpl` must not touch its children

**The rule:** the destructor releases its own resources only. It must
not zero its children's `m_parentProcess`, and only a root ProcessImpl
(no parent) owns `m_shared`.

**Why:** a parent ProcessImpl outlives its children's ProcessImpl
objects, even when the OS processes exit in another order. Clearing the
child's parent pointer to "fix" a crash in code reading
`m_parentProcess` hides a lifetime bug and races with the child's
threads.

**How to apply:** for a crash reading `m_parentProcess`, find why the
parent went away while a child was alive and fix that, or have the child
copy what it needs from the parent when it is created.
