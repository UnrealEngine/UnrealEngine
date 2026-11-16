# Workflow: fix one error at a time

How to drive a large build under UBA to zero errors. Two habits waste the
most time:

1. **Letting the build run past the first failure.** Later failures,
   hung children and their logs bury the root cause. The first failure is
   the only one whose state you can trust.
2. **Polling and timeouts.** `sleep; grep` loops and long timeouts are
   dead time and hide the actual problem.

## The loop

### 1. Stop on the first failure

Run the build so it stops on the first failed process. UbaNinja has
`-stop-on-error` for this. Copy the session log directory before the
next run reuses it. Do not write a watcher script around the build.

### 2. Find the failing process's log

The build output names the failing process. Its per-process debug log is
in the session's `log/` directory; see
[07-debugging-details.md](07-debugging-details.md#part-a--finding-the-logs).
If the build deletes session logs on exit, fix that first.

### 3. Extract the command line

The top of the per-process log has the exact command that ran. Capture
the cwd and environment too.

### 4. Run it without UBA

Same command, cwd and environment, with nothing from UBA loaded.

- **Fails:** a build-side problem (missing input, broken script,
  environment). Not a UBA bug.
- **Passes:** UBA is the cause. Continue.

### 5. Run it under UbaCli

Walk the ladder in [00-debugging.md](00-debugging.md#2-narrow-the-repro--the-ubacli-ladder),
usually starting with `UbaCli local <cmdline>`.

- **Fails:** you have an isolated repro. Iterate on it.
- **Passes:** the failure needs the full multi-process build. Diff the
  failing process's log against the passing UbaCli log. The first lookup,
  errno or RPC that differs is the bug.

### 6. The log stops with no error

If the failing log simply ends mid-call, the process died hard and its
signal handler logged nothing. Ways to get more, cheapest first:

- Read the host's error line for that process; it names the cause (see
  "Exit 9666" in [07-debugging-details.md](07-debugging-details.md)).
- Get a core or a breadcrumb file from the crash handler (Recipe B-4 in
  [07-debugging-details.md](07-debugging-details.md)).
- Build `libUbaDetours.so` with ASan or UBSan if the crash may be in
  detour code.

### 7. Fix, rebuild, restart

Rebuild what the change needs (see
[02-build-and-deploy.md](02-build-and-deploy.md); the stub blob is the
usual miss), restart the build, and go back to step 1 with the new first
failure.

## Rules for every iteration

- **No `sleep`, no `timeout`, no watcher loops.** Wait for the build to
  exit, or run it in the background and read its output when it ends.
- **First error only.** Do not collect a list of failures from one run.
- **Every failure is real.** A flaky failure is a load-dependent bug, not
  noise.
- **Repro before changing detour code.** Steps 4 and 5 come first. If
  UbaCli passes, the bug is multi-process, scheduling or RPC, and the
  evidence is still a log diff.
- **A hang is a failure too.** Capture `/proc/<pid>/stack`, `status`,
  `syscall` and the tail of the process log, then treat it as the next
  first error (see [04-process-lifecycle.md](04-process-lifecycle.md)).
