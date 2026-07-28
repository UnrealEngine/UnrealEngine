---
name: 'Async Loading (ALT2 / Zen loader)'
purpose: 'The multithreaded package loader that constructs, serializes and post-loads UObjects either on or off the game thread (`AsyncLoading2.cpp` and siblings in this directory).'
status: production
---

## Purpose

The active editor and runtime loader are both the Zen loader (`AsyncLoading2.cpp`). It can run some steps — package-summary processing, export serialization — in parallel across loader worker threads.

## Usage Notes

- **The game thread cannot discover a package's objects until that package finishes loading.** `StaticFind`, the object iterators, and soft-object resolution exclude every object still owned by the loader when called from any non-loader thread. This is not only race avoidance: it stops the game thread taking a handle to an object that has not been fully serialized and constructed. Do not reintroduce the pre-filter workaround of spotting a not-ready object (`RF_NeedLoad`) and force-serializing it (`Preload`) by hand — the correct state is that it is not findable yet.
- **The two loading phases exist for the loader, not the game thread.** An object is first constructed/serialized, then marked ready once it is safe to find. Loader threads scope their own visibility to see ready objects so that one object's `PostLoad` can resolve siblings loaded in the same batch; the game thread sees neither state. Never widen that scope from a non-loader thread — the one defensible use is an existence-only check ("is this still loading?") to defer a decision, never to dereference.
- **A loading object reachable from another thread is also a data race — but only while loading runs concurrently with the game thread.** During engine boot / initial load the loader runs single-threaded on the game thread, which therefore handles still-loading objects legitimately. Any "loading object seen on the game thread = bug" assertion must gate on `IsAsyncLoadingMultithreaded()`, or it fires false positives at startup; the engine's existing leak-detector ensures do exactly this.
- **`PostLoad()` does not always run on the game thread.** The common case runs it on the game thread once the object is ready. A class that overrides `IsPostLoadThreadSafe()` to return `true` has `PostLoad` run on a loader worker while the object is still loading. Do not assume game-thread affinity inside `PostLoad` unless you look at the `IsPostLoadThreadSafe()` first.
- **A synchronous load *during* loading forces a flush, and a dependency cycle would trigger a partial load.** `LoadObject` / `LoadPackage` / `StaticLoadObject` from inside `Serialize`, `PostLoad`, or construction blocks to flush the requested package, serializing work that would otherwise pipeline. If that package is already on the loading stack (a circular dependency), the loader breaks the cycle by releasing it *partially loaded* — the caller gets an object that is not fully deserialized/post-loaded, and which package ends up partial depends on load order, so the outcome is non-deterministic. Diagnose via the `LogStreaming` "Partially loaded package … to avoid deadlock when it was recursively flushed" line and the "Unique Partial Flushes" loader stat.

## Adding new code

- **Publishing `this` during construction / `PostInitProperties` / `Serialize`** — registering a multicast delegate, inserting into a shared container, writing into an already-visible object? Guard it with `if (!IsInAsyncLoadingThread() && !IsInParallelLoadingThread())` and otherwise defer the publish to `PostLoad()`. Both predicates are required: the single-threaded loader uses the async-loading thread, the parallel loader uses worker threads. This is the standard fix for the object visibility leak above and is used throughout the engine (e.g. Niagara and GameplayEffect components).
- **Pulling in another asset from `Serialize`, `PostLoad`, or construction?** Express it as an imported / soft reference the loader resolves for you, not a synchronous `LoadObject` / `LoadPackage` — sync-loading here forces a flush and risks the partial-load cycle above. `PostLoad` is the most likely place this creeps in once `Serialize` is handled.
- **Thread-unsafe work in a serializer, or a serializer that recurses into other loads?** Exclude the class from parallel serialization via `ParallelPreloadExclusions` (engine list in `BaseEngine.ini`, project list in `FortniteGame/Config/DefaultEngine.ini`); remove the entry once the class is made safe.
- **An `IsPostLoadThreadSafe()` class that now needs a thread-unsafe publish?** Do not add a new hook. Move the unsafe work into `PostLoad()` and drop the `IsPostLoadThreadSafe()` override (returning `PostLoad` to the game thread), and push the genuinely thread-safe work earlier into `Serialize` / `PostSerialize` so it still runs on the worker.

## Testing

- Loader tests live outside this module (and outside CoreUObject) in `Engine/Source/Runtime/Engine/Private/Tests/Loading/AsyncLoadingTests_*.cpp` — deadlock, recursive-load, flush, and post-load-readiness coverage.
- Leaks of still-loading objects are found by the race detector / TSAN, not by `check()`/asserts — the crash, if any, lands later and unrelated. Treat a non-reproducing crash under async loading as a newly-exposed race and reproduce it under an instrumented (race-detector) build rather than dismissing it as flaky.

## Performance Expectations

- Any code reachable from `Serialize` or UObject construction may run concurrently on loader worker threads and must be safe against shared/global state, or its class must be listed in `ParallelPreloadExclusions`. Introducing unsynchronized shared-state mutation on this path is a race, not a perf tradeoff.

## See also

- `../../../README.md` — CoreUObject module README (owns `UClass`/`UObject` lifecycle this loader drives).
