---
name: 'Async — Task Scheduling'
purpose: 'The task-scheduling subsystem shared by the whole engine: one work-stealing worker pool (LowLevelTasks::FScheduler) fronted by the modern UE::Tasks API and the classic FTaskGraphInterface/TGraphTask.'
status: 'production'
status_remark: 'UE::Tasks is the preferred surface; the classic TaskGraph is a maintained compatibility layer'
---

## Purpose

Three layers, all sharing a single process-wide worker pool:

- `Async/Fundamental/` holds the `LowLevelTasks` scheduler that owns that pool; every task in the process ultimately runs on it.
- `UE::Tasks` (`../../Tasks/`) is the modern high-level API.
- The classic `FTaskGraphInterface`/`TGraphTask` (`Async/TaskGraph*.h`) is a compatibility layer over the same scheduler.

The rest of `Async/` is synchronization primitives (mutexes, events, `ParkingLot`), not task scheduling, and is out of scope here.

## Status

- `UE::Tasks` is a superset of the classic TaskGraph — including named-thread and local-queue execution — and is the surface for all new code.
  The `TGraphTask`/`FGraphEventRef` API is maintained for source compatibility, not extended.

## Usage Notes

- **Choosing an API.** Use `UE::Tasks` for all new code; you should not need to reach for the classic `FTaskGraphInterface`/`TGraphTask`. The two things it was
  historically needed for are both handled without it:
  - Named-thread execution: pass the appropriate `EExtendedTaskPriority` to `Launch`.
  - Interop with an API that hands out `FGraphEventRef`: bridge through `UE::Tasks::Private`. Those bridges are deliberately private, temporary glue slated for
    removal with `FGraphEventRef` — do not build new code on them.
- **Never hard-block a worker.** `UE::Tasks`, TaskGraph "AnyThread" work, and `ParallelFor` all share the one worker pool, so a blocking wait from inside a task
  can oversubscribe or deadlock it. `FTask::Wait()` deliberately tries to run the awaited task inline on the current thread instead of sleeping — express
  ordering as prerequisites/pipes rather than waiting. Long-running or blocking work (blocking I/O, waiting on an external process) belongs on a dedicated
  `FRunnable` thread, not a task.
- **No workers means inline execution.** Before the scheduler's workers are started during engine init, and in single-threaded configurations (`-nothreads`, some
  commandlets, forked children), the worker count can be 0 and tasks run inline on the launching thread. Do not assume concurrency.

## Testing

- `../../../Tests/Tasks/` covers `UE::Tasks`; `../../../Tests/Async/TaskGraphTest.cpp` covers the classic TaskGraph; scheduler internals are stress-tested under
  `Private/Async/Fundamental/`.
- Concurrency correctness here is timing-shaped and is exercised primarily by stress/soak runs rather than by deterministic unit assertions.

## Adding new code

- Adding a high-level way to launch, join, or order work? It belongs on the `UE::Tasks` surface in `Tasks/`, not as a new `TGraphTask` subclass.
- Need work serialized relative to other work? Use `UE::Tasks::FPipe`, not a new named thread — the `ENamedThreads` set is effectively closed, and adding to it
  touches every scheduling path.
- Changing worker counts, work-stealing, or wake-up policy? That is the `LowLevelTasks` scheduler in `Async/Fundamental/`, which underpins every task in the
  process; validate broadly, not with local benchmarks.
- Is it a synchronization primitive rather than a scheduler? It belongs elsewhere in `Async/`, not here.

## Deviations

- The task-scheduling code, with its heavy use of atomics and high-performance lock-free containers, is meant to run completely in the open, outside AutoRTFM
  transactions.

## Performance Expectations

- The scheduler and its per-worker local queues are on the hot path of every task in the engine; keep new code there allocation-free and free of lock contention.

## See also

- `../../Tasks` — the `UE::Tasks` front-end; same subsystem, preferred surface for new code.
- `Fundamental/Scheduler.h` — the `LowLevelTasks` scheduler and shared worker pool.
- `ParallelFor.h` — data-parallel front-end onto the same pool.
- `../../../README.md` — parent Core module.
