# AutoRTFM User Guide

**Author**: [John Stiles](mailto:john.stiles@epicgames.com)  
**Team**: Verse - AutoRTFM  

# Context

A core Verse language feature is the ability to “roll back” changes to the state of execution when
failures are encountered, making it appear as if nothing has changed. Verse code is allowed to wrap
almost any operation within a failure scope, and runtime failures can occur at any point, so very
little in Verse is truly exempt from rollback. dSTM will also use this ability to abort and retry a
transaction whenever a remote `TObjectPtr` is dereferenced.

Before AutoRTFM was enabled, rollback was handled using explicit callbacks in 
[Verse::Stm](https://docs.google.com/document/d/1gQlVTJigO4AdpljegaRe9hDGIeaLfqgJLq1p6z8QBNE/edit?tab=t.0)
and this is still used on the client. However, servers now use AutoRTFM instead, and automatically
support most forms of rollback without any programmer involvement. However, AutoRTFM has limitations
around threading and resource sharing which sometimes require very careful thought.

# AutoRTFM Rollback

## Live in Production

The goal of AutoRTFM is to automatically implement rollback for single-threaded code. The basics of
this approach are covered in Phil Pizlo’s blog post,
[Bringing Verse Transactional Memory Semantics to C++](https://www.unrealengine.com/en-US/tech-blog/bringing-verse-transactional-memory-semantics-to-c).
Note that this post discusses AutoRTFM as being compiled into the binary as of Release 28.10
(January 2024), and that’s technically correct, but it wasn't actually *enabled* on live servers at
that time. AutoRTFM was disabled shortly after launch due to server stability issues.

After the initial launch attempt, the team regrouped and devised a more robust launch plan. AutoRTFM
was then successfully enabled for a small percentage of VkPlay games on public servers in Release
34.10 (March 2025). As of Release 36.20 (July 2025), AutoRTFM is fully enabled for all VkPlay and
VkEdit sessions. The ability to disable AutoRTFM in production is deprecated. Valkyrie is no
longer tested in the AutoRTFM-off path, and features like the new VM rely on AutoRTFM to function.

When AutoRTFM is enabled, almost all game logic on the main thread automatically supports rollback
without manual intervention. Unfortunately, some things have side effects that simply can’t be
undone automatically—for instance, you can’t un-send a network packet after it’s been sent!—so more
complex or multi-threaded code will need to be aware of the implementation details of AutoRTFM.
Fortunately, most of the time, your existing code will work as-is, and no additional work will be
necessary.

## Open and Closed Code

AutoRTFM is designed around an Epic-internal fork of the Clang compiler. This version 
of Clang is responsible for adding transactional instrumentation to our code. For performance 
reasons, though, we don’t always run with this instrumentation enabled; instead, AutoRTFM 
is designed to compile all of our code twice. One version is the typical, uninstrumented 
form that you would expect from a normal Clang build, more or less—by convention, we refer 
to this form as “open.” The other version is compiled with our extra transactional logic 
mixed in—our convention is to call this instrumented form “closed.” Open and closed versions 
of almost all functions coexist in our binaries. 

Programs start off in the “open” state; in situations where rollback is needed, we transition 
into the “closed” state via `AutoRTFM::Transact`. This function is responsible for teleporting 
us to the matching, “closed” form of the currently-running code. 

## Instrumentation

In transactional mode, writes to heap memory occur in real-time, but they are also closely 
tracked so that they can be undone if necessary. We also wrap some low-level APIs like 
`malloc` and `free` to make them transactionally safe. Function pointers to “open” functions 
are dynamically rerouted to their “closed” equivalent so that we don’t accidentally escape 
from “closed” code into its “open” form. Finally, we maintain a list of deferred tasks 
to perform at the conclusion of the transaction.

## Committing

If the transaction reaches the end of its `Transact` block without being aborted, it has 
succeeded and will be committed. To do this, we execute our list of `CommitTasks` which 
are responsible for handling all deferred operations. For instance, we always defer `free(MyData)` 
to commit time, via the `CommitTasks` list, instead of calling `free` immediately; this 
allows us to resuscitate the block of heap memory if the transaction is aborted. Once 
the commit tasks are complete, we return to the “open” state and discard any heap tracking 
information. Users can also defer work to the end of a transaction by calling `AutoRTFM::OnCommit` 
to add their own callbacks to the commit task list. Commit tasks are run in first-in, 
first-out order.

## Aborting

Conversely, if `AutoRTFM::AbortTransaction` is called anywhere within a `Transact` block, 
the transaction is considered to be aborted and must be rolled back. In other words, AutoRTFM 
is now responsible for undoing all changes made within the transaction; we must teleport 
execution straight to the end of the `Transact` block, while maintaining the illusion 
that nothing at all has changed. Our heap-write tracking data is used to undo all transactional 
changes to the heap, and we additionally have a list of `AbortTasks` to execute. As you 
might expect, these `AbortTasks` are the parallel opposite of the `CommitTasks`. For instance, 
we need to ensure that memory isn’t just leaked if the user calls `malloc(Size)` and then 
aborts the transaction. This is handled by generating an `AbortTask` inside of `malloc` 
which frees the allocated data; in the event of an abort, this saves us from a leak.

There are actually two abort task lists, which run at different points relative to the heap
rollback. Work registered with `AutoRTFM::OnPreAbort` runs *before* the heap is rolled back,
while work registered with `AutoRTFM::OnAbort` runs *after* the rollback is complete. Both
lists are run in first-in, last-out order.

### Writes to fresh allocations

Writes to memory allocated in the active transaction are never added to the write log. Open
code can modify that memory and rely on `OnAbort` to compensate (for example, when releasing
an added `TSharedPtr` reference). Because the write log is undone before `OnAbort` runs,
replaying a logged write would restore stale bytes and clobber the open change. An allocation
made by a parent transaction is not fresh in a nested child, so aborting the child undoes the
child's writes to that memory; committing the child transfers its allocations to the parent.

## Other transaction callbacks

Beyond `OnCommit`, `OnPreAbort` and `OnAbort`, a few more callbacks let you hook into the
transaction lifecycle:

- `AutoRTFM::OnComplete` runs after the outermost transaction has fully finished, whether it
  committed or aborted. It runs after all the commit and abort tasks, and after any retries.
  Its work list runs in first-in, first-out order.
- `AutoRTFM::OnRetry` runs when the outermost transaction is retried as a result of
  `AutoRTFM::CascadingRetryTransaction`, after the abort tasks have run and before the
  transaction is restarted. Its work list runs in first-in, first-out order.
- `AutoRTFM::PushOnCommitHandler` and `AutoRTFM::PushOnAbortHandler` register keyed handlers
  that can later be removed with the matching `PopOnCommitHandler`, `PopOnAbortHandler`,
  `PopAllOnCommitHandlers` or `PopAllOnAbortHandlers` calls. These are useful for scoped
  mutations that need a commit or abort handler in place only until execution reaches the end
  of the relevant scope.

These callbacks behave specially when invoked from open code rather than closed code. By
default `OnCommit` runs its work immediately, while `OnPreAbort`, `OnAbort`, `OnComplete`,
`OnRetry` and the push/pop handlers ignore it. Passing `AutoRTFM::EOpenBehavior::SameAsClosed`
instead registers the work with the active transaction as if the call had been made from
closed code, provided there is one.

## Stack Lifetime and Callbacks

`AutoRTFM::AbortTransaction` uses `longjmp` to return to the `Transact` frame without
running C++ destructors in the frames it skips. By the time a deferred transaction
callback runs, the scope that registered it may have ended.

- **Do not capture pointers or references to local objects in deferred transaction callbacks.**
  This includes `this` when the object is local. Capture the data itself by value, or
  capture an owning handle that keeps the object alive until the callback runs.
- **Do not rely on destructors to clean up non-transactional state on abort.** If a
  scope guard changes state that rollback does not restore, such as an atomic counter,
  register the abort cleanup with `PushOnAbortHandler` and remove it on normal scope
  exit with `PopOnAbortHandler`.
- **Do not store stack addresses in thread-local or global structures from closed code.**
  If an abort skips the scope that owns a list node, the list can still hold a dangling
  pointer when an abort handler traverses it.

## Hazards

Some APIs are inherently multi-threaded; these are considered hazards in AutoRTFM, since 
our transactional model only has a single-threaded view of the world. These APIs intentionally 
trigger a language failure and will need to be manually fixed up by a programmer. For 
instance, atomic operations such as `std::atomic<>` are considered unsafe because they are 
designed to communicate state across threads; it would be possible to automatically roll 
back an atomic increment with an atomic decrement, but in general this wouldn’t be sufficient 
to guarantee correct behavior of the entire program. The AutoRTFM team has designed transactionally 
safe primitives like critical sections (`FTransactionallySafeCriticalSection`) and mutexes 
(`FTransactionallySafeMutex`), but these must be manually replaced in the code because 
they are a little more complex, and take more memory, than a plain `FCriticalSection` 
or `FMutex`. 

## Resource Locking

The approach for resource locking within a transaction is that, once a lock is taken or 
a resource is acquired, that lock or resource is always held until the end of the transaction. 
That is, calling `FTransactionallySafeCriticalSection::Unlock` within a transaction will 
not immediately release the lock; instead, it enqueues a `CommitTask` entry responsible 
for unlocking the resource. Because the AutoRTFM thread maintains its lock for the duration 
of the transaction, it is free to re-acquire or re-lock the resource within the same transaction 
at will; this is important, because otherwise, we would quickly deadlock.

Holding resource locks is an important principle, because it prevents the transactional 
state from being exposed to other threads prematurely. In other words, transactional changes 
shouldn’t be visible to other threads while the transaction is still in flight. This wouldn’t 
be safe, because the transaction is still in a provisional state and might be rolled back—we 
don’t want other threads to see or act on those changes until the transaction is fully 
committed. (For that matter, immediate unlocks would also make rollback *itself* a threading 
hazard, since the heap rollback code doesn’t know about critical sections or mutexes, 
and won’t take any locks while it is undoing heap changes.)

## Nesting

It is legal to nest a sub-transaction inside of a transaction, and it is safe to abort 
the sub-transaction within the outer transaction. Aborting an outer transaction will roll 
back all the work performed in the sub-transaction as well, even if those inner transactions 
succeeded and were committed. In general, aborting a transaction should always roll back 
*everything* that happened inside of that transaction—even if that includes an inner 
sub-transaction.

## Missing Closed Code

In some cases, we don’t have the “closed” version of a function at all. For instance, 
Unreal Engine includes some libraries like [Oodle](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-oodle-in-unreal-engine) 
and [EOS](https://dev.epicgames.com/documentation/en-us/unreal-engine/online-subsystem-eos-plugin-in-unreal-engine) 
as precompiled binaries; we also compile some code with specialized compilers like [Intel 
ISPC](https://ispc.github.io/ispc.html) that don’t support instrumentation. In these cases, 
we are required to manually go into the “open” state via `UE_AUTORTFM_OPEN` or `AutoRTFM::Open` 
before calling these functions. However, for an abort to properly undo these changes to 
the heap, callers are required to *manually* inform the AutoRTFM runtime about any heap 
memory that the code will write to—crucially, before the write occurs!—via 
`AutoRTFM::RecordOpenWrite`. 

Obviously, this extra work is complex and undesirable. If calling an open function from 
closed code cannot be avoided, consider wrapping the work in a helper function. If it 
is feasible, design the code so that heap writes do not need to be undone at all—e.g., 
only write to a short-lived scratch buffer that will be destroyed before the transaction 
is complete, or maintain a persistent scratch buffer where the contents are always assumed 
to be clobbered across transactions.

## Mixed Open and Closed Code

When trying to resolve AutoRTFM incompatibilities, it is tempting to consider invoking 
large, complex functions in the “open”—thereby dodging all hazards—and then registering 
an `OnAbort` handler to undo its effects. However, this is dangerous and should be avoided. 
This approach can lead to new, subtle transactional hazards:

- Locks will be released before the transaction is finished. This exposes transactional 
  changes to other threads while the transaction is still in a provisional state. Also, 
  if a rollback occurs, this becomes a second thread hazard, because locks won’t be taken 
  at all during the rollback.  
- An “open” block cannot free or reallocate memory that was allocated in a “closed” block.
  (Reason: When allocating, the closed code will also have created an abort handler to 
  free its memory. Those callbacks will still run if the transaction is aborted, but the 
  pointer passed to Free will already have been deallocated; in short, it will lead to a 
  double-free.)  
- The above-mentioned reallocation hazard also extends to classes which implicitly reallocate 
  memory on your behalf. In particular, innocuous methods like `TArray::Add()` can become 
  very dangerous when both open and closed code add items to the same array.  
- Passing ownership of non-trivial objects across the open-closed boundary can lead to 
  memory handling errors. For instance, if you have an `FString` that was created in “closed” 
  code, and assign a new value to it from an “open” block, this is unsafe. We have a special mechanism 
  which is designed to allow returning a non-trivial object from `AutoRTFM::Open` into closed 
  code by making a copy; this must be handled on a type-by-type basis.  
- Altering the same bytes of memory from both “open” and “closed” code in the same transaction 
  can lead to hard-to-diagnose silent rollback failures. 
  (Reason: heap changes made in the open are not tracked and can’t be undone automatically, 
  as you probably know. But if we subsequently make a write to the same range of heap memory 
  from “closed” code, the instrumentation will log the write so that it can be undone. 
  Unfortunately, we already changed the data, so the true “original” value is already gone, and we
  log the already-changed value. If an abort occurs, this behavior is sometimes harmless, and 
  other times very wrong.)

These hazards can be extraordinarily difficult to debug once they have occurred.

To help identify writes made in the closed, and then within the same transaction, in the 
open, you can use the AutoRTFM sanitizer.

### The sanitizer and threads

Every thread owns its own transaction nest, and the sanitizer tracks each nest separately. A
thread's open writes are compared only against the closed writes of that thread's own
transactions, so transactions on different threads never see each other as conflicts, and the
closed-write bookkeeping (the hot path) takes no lock. A closed write on one thread followed by
an open write to the same memory on another thread is a data race between the threads rather
than the hazard described above, and the sanitizer does not report it; use a race detector for
that. `AutoRTFM::Sanitizer::AnyTransactionsInFlight()` remains process-wide: it is true while any
thread has a transaction running.

## Fixing Transactional Issues

When code hits an AutoRTFM hazard or missing closed function, **prefer fixing the issue in closed
code without adding `Open`, `OnCommit`, `OnAbort`, or other transaction callbacks.** Automatic
heap rollback is far simpler to reason about and much less error-prone than manual compensation.

### Preferred Order of Fixes

Work down this list in order and stop at the first option that applies:

1. **Keep the code closed and fix the underlying hazard directly.**
   - Replace `FCriticalSection` / `FMutex` with `FTransactionallySafeCriticalSection` /
     `FTransactionallySafeMutex`.
   - Replace atomics with non-atomic state protected by `FTransactionallySafeMutex`.
   - Make the callee available in closed code: enable instrumentation for the function or its
     module, narrow an overly broad `AUTORTFM_DISABLE`, or use an
     [external mapping file](ExternalMappings.md) (`.aem`) for eligible symbols.
2. **Mark truly non-transactional paths as `AUTORTFM_DISABLE`.**
   - If the failing code should never execute inside a transaction, annotate it (or its enclosing
     class) with `AUTORTFM_DISABLE` (or use `AutoRTFM::UnreachableIfClosed()` as a short-term
     step). See [ModesAndAttributes.md](ModesAndAttributes.md).
3. **Use `Open` or explicit callbacks only as a last resort.**
   - Reserve them for effects that cannot be rolled back automatically, such as I/O, networking,
     OS calls, or handing work to another thread. Keep each operation small and self-contained,
     and review the side effects of everything it calls.

### Why to Avoid Explicit Transaction Callbacks

Explicit callbacks break the normal top-to-bottom execution model of C++ and introduce subtle bugs
that are difficult to spot in review:

- **Capture lifetimes:** A deferred callback can outlive the scope that registers it—often until
  the *outermost* transaction finishes. Capture data by value or via an owning handle rather than
  capturing a pointer or reference to a local variable or short-lived object (see
  [Stack Lifetime and Callbacks](#stack-lifetime-and-callbacks)).
- **`OnCommit`** defers work until the *outermost* transaction commits (not at the call site, and
  not when a nested transaction commits). Code later in the same transaction cannot see the
  deferred update. Calling anything non-trivial (delegates, broadcasts, virtuals, `UObject`
  methods, allocators, or locks) can trigger unexpected transitive side effects or re-enter other
  systems. Once commit tasks run, the transaction cannot abort.
- **`OnAbort`** runs after heap writes are rolled back. Manual undo is easy to get partially wrong,
  missing secondary state such as caches, reference counts, or listeners. Mixing open mutations
  with closed writes to the same memory also risks silent rollback corruption or double-frees (see
  [Mixed Open and Closed Code](#mixed-open-and-closed-code)).
- **Avoid `OnPreAbort`** for general fixes. It runs *before* heap rollback, immediately after
  `longjmp`, when objects may be partially constructed or half-mutated—and the heap rollback that
  follows can overwrite its writes.
- **Avoid `OnComplete`** for general fixes. It carries the same lifetime and
  transitive-side-effect risks as `OnCommit`, while also requiring the callback to remain valid
  whether the transaction commits or aborts.
- **Retries (and `OnRetry`):** Transactions can be aborted and retried (for example, by dSTM when
  dereferencing a remote `TObjectPtr`). A retry can execute the same open operation again; if abort
  cleanup misses a side effect, that effect can accumulate across attempts. Reserve `OnRetry` for
  retry coordination, not working around hazards.

### Why `PushOnAbortHandler` / `PopOnAbortHandler` Exist

Because an abort uses `longjmp` and skips C++ destructors, `PushOnAbortHandler` and
`PopOnAbortHandler` exist for RAII types whose cleanup must still run if the transaction aborts.
Register a keyed handler in the constructor and remove it with `PopOnAbortHandler` in the
destructor; if an abort skips the destructor, the handler runs in its place. See
[Stack Lifetime and Callbacks](#stack-lifetime-and-callbacks).

## Command line flags

AutoRTFM can be controlled with the following `dpcvars`, which can be combined with a 
comma. 

NOTE: Be aware that these settings are ignored in Shipping builds!

| AutoRTFM mode  | Server Flags                              |
| :------------- | :---------------------------------------- |
| Disable        | `-dpcvars=AutoRTFMRuntimeEnabled=off`      |
| Enabled        | `-dpcvars=AutoRTFMRuntimeEnabled=on`       |
| Force-disabled | `-dpcvars=AutoRTFMRuntimeEnabled=forceoff` |
| Force-enabled  | `-dpcvars=AutoRTFMRuntimeEnabled=forceon`  |

| Retry Validation Mode | Server Flags                           |
| :-------------------- | :------------------------------------- |
| Disable               | `-dpcvars=AutoRTFMRetryTransactions=0` |
| Retry non-nested      | `-dpcvars=AutoRTFMRetryTransactions=1` |
| Retry nested too      | `-dpcvars=AutoRTFMRetryTransactions=2` |

The following flag controls what happens when the runtime hits an internal abort. The
`default` value leaves the current setting unchanged.

| Internal Abort Action                  | Server Flags                                   |
| :------------------------------------- | :--------------------------------------------- |
| Leave unchanged (default)              | `-dpcvars=AutoRTFMInternalAbortAction=default` |
| Crash on an internal abort             | `-dpcvars=AutoRTFMInternalAbortAction=crash`   |
| Recover via a normal transaction abort | `-dpcvars=AutoRTFMInternalAbortAction=abort`   |

The following flags configure the AutoRTFM sanitizer and are only present in builds compiled
with sanitizer instrumentation (the `-fsanitize=autortfm` compiler flag). For the sanitizer
mode, the `default` value leaves the current setting unchanged.

| AutoRTFM Sanitizer Mode   | Server Flags                             |
| :------------------------ | :--------------------------------------- |
| Leave unchanged (default) | `-dpcvars=AutoRTFMSanitizerMode=default` |
| Disable                   | `-dpcvars=AutoRTFMSanitizerMode=disable` |
| Warn on failure           | `-dpcvars=AutoRTFMSanitizerMode=warn`    |
| Error on failure          | `-dpcvars=AutoRTFMSanitizerMode=error`   |

| Record Closed-Write Callstacks | Server Flags                                              |
| :----------------------------- | :------------------------------------------------------- |
| Disable                        | `-dpcvars=AutoRTFMSanitizerRecordWriteCallstacks=disable` |
| Enable                         | `-dpcvars=AutoRTFMSanitizerRecordWriteCallstacks=enable`  |
