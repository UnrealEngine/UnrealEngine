---
name: MassCore
purpose: 'The Engine-free Mass ECS runtime: entity manager and storage, archetypes, queries, processors/observers, deferred command buffers, entity relations, and element expressions, plus the shared Mass vocabulary - depending only on Core, CoreUObject, and TraceLog.'
status: production
status_remark: 'recently absorbed the ECS runtime formerly in MassEntity'
---

## Status

Started as a small vocabulary split under `MassEntity` and has since absorbed the entire ECS runtime. `MassEntity` retains the Engine binding (per-world subsystem, processing phase manager, settings) plus `UE_DEPRECATED_HEADER` forwarders (deprecated across 5.8-5.9) mapping its old flat headers to the `Mass/`-prefixed ones here (e.g. `MassEntityManager.h` -> `Mass/EntityManager.h`). New code includes the `Mass/` header and depends on `MassCore`, not the shim.

Single-threaded entity storage is being removed: the single-threaded init params and storage are `UE_DEPRECATED(5.8)`; `FConcurrentEntityStorage` (via `FMassEntityManager_InitParams_Concurrent`) is the destination, and new code must not assume single-threaded storage.

`FMassSystem` / `TMassSystemTraits` (`MassSystem.h`) is the canonical way to declare an external system as a Mass dependency for thread-safety analysis; the older `TMassExternalSubsystemTraits<USubsystem>` path (`Mass/ExternalSubsystemTraits.h`) survives only as a bridged legacy surface.

## Usage Notes

- The module has no startup logic of its own (`FDefaultModuleImpl`). World- and settings-aware behavior arrives through hooks published at `MassEntity` startup - system-instance resolution, the VisualLogger recording sink, world utils, the element-bitset registry, and the configured chunk size are all bound there, and the set grows. A manager initialized before that publish runs on compiled-in defaults with unbound hooks - `FMassEntityManager::Initialize` ensures on it, and the fix belongs at the manager's creation site (load `MassEntity` first). Processes that deliberately run MassCore alone legitimately operate on the defaults.
- Engine-hosted consumers get their per-world manager from `UMassEntitySubsystem` (in `MassEntity`); construct `FMassEntityManager` directly only when hosting Mass outside a `UWorld`, held by `TSharedRef`/`TSharedPtr` (it derives `TSharedFromThis` and is an `FGCObject`) with `Initialize()` called before use.
- Prefer deferred mutation: structural changes during processing go through the command buffer (`FMassEntityManager::Defer()`); synchronous mutators exist but are unsafe mid-iteration.
- Declaring a `USubsystem` as a Mass dependency: `UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(...)` next to the subsystem's companion `FMassSystem`-derived `USTRUCT` in its header, `UE_DEFINE_MASS_SUBSYSTEM_WRAPPER(...)` in its `.cpp`. The `DEFINE` must live in the `.cpp`: it references the `MassCore` symbol `RegisterStaticSubsystemWrapper`, so emitting it from a header leaks a `MassCore` link dependency onto every includer.
- System/subsystem traits default to `GameThreadOnly = true`; a wrapper that gets this wrong silently mis-schedules Mass work across threads rather than failing loudly. Fragments must be trivially copyable unless the author opts out via `TMassFragmentTraits<T>::AuthorAcceptsItsNotTriviallyCopyable = true`.
- Element-expression text serialization is compiled out in Shipping (`WITH_MASS_EXPRESSION_SERIALIZATION`, set in `MassCore.Build.cs`); Shipping code must build queries/expressions from C++, never by parsing strings.
- The manager and command paths are AutoRTFM-aware (open regions, on-abort handlers, transactionally-safe locks); changes there must preserve transactional safety.

## Testing

- No in-tree tests; the runtime is exercised by `Engine/Source/Developer/MassEntityTestSuite` (UE Automation - author new tests there), whose cases are auto-converted into Catch2 peers in the `MassTests` program. The `testableEnsureMsgf` / `testableCheckf` macros (`Mass/TestableEnsures.h`) let tests drive validation paths that would otherwise `check`-crash: inside a `UE::Mass::Test::FInProgressTestScope` they log-and-continue.

## Dependencies

- Must stay limited to `Core`, `CoreUObject`, and `TraceLog`. The Engine-free base is the point of the module: the whole Mass stack sits on it and it must remain usable from world-less programs and tools, so anything heavier lands on every consumer. A dependency on `Engine`, `MassEntity`, or any gameplay/AI Mass module reintroduces the coupling the split removed.
- World or subsystem knowledge is reached via the hook pattern (publish at `MassEntity` startup), never via a module dependency.

## Adding new code

- Does it need `UWorld`, subsystem lifetimes, settings objects, or tick/phase scheduling? -> `MassEntity`. Bridges to rendering/physics/navigation -> `Engine/Source/Runtime/Mass/MassEngine`. Gameplay-facing -> `MassGameplay`/`MassAI`. Pure ECS mechanics or shared Mass vocabulary -> here.
- If the runtime here must call world/Engine behavior, add a hook bound from `MassEntity` startup rather than a dependency.
- New public header -> under `Public/Mass/`, included as `#include "Mass/Foo.h"`. The headers at the `Public/` root (`MassSystem.h`, `MassCoreTypes.h`, `MassCoreConcepts.h`, `MassLogging.h`, the `MassElementExpression*` family) are grandfathered; do not add more.
- `Internal/` (`MassArchetypeData.h`, `MassCoreModuleState.h`) exposes storage internals and module-state plumbing to tightly-coupled callers (the test suite, `MassEntity`); it is not a general extension surface.
- Moving a header down from `MassEntity`? Leave a `UE_DEPRECATED_HEADER` forwarder at the old path.
- Adding a new element category? A new `FMassElement`-derived `USTRUCT` alone is not tracked: extend `EElementType`, `FElementBitSet::DetermineElementType`, and the aggregate bitsets built in `FElementBitSet::OnTypeRegistered` together, with a `UE::Mass::IsA<>` specialization and a `DECLARE_NEWTYPEBITSET` line.
- Adding entity-mutation API? Provide it on the command-buffer path and check whether it must be safe during processing (it usually must).

## Deviations

- Public headers live under `Public/Mass/` with unprefixed names (`EntityHandle.h`, not `MassEntityHandle.h`), included with the `Mass/` prefix. Reason: the `Mass/` directory carries the namespacing and keeps the canonical post-split surface distinct from the legacy `Mass*`-named forwarders still in `MassEntity`.
- `FMassEntityManager` is a `TSharedFromThis` `FGCObject` struct, not a `UObject`, and `UMassProcessor` and other `UCLASS`es live here with no `Engine` dependency. Reason: the runtime must be constructible and usable in Engine-free processes; `UMassEntitySubsystem` (in `MassEntity`) only hosts the default per-world instance. Do not "fix" this by adding Engine-typed members.

## Performance Expectations

- `FMassEntityQuery::ForEachEntityChunk` and the processor execution path are the framework hot loop; archetype matching is cached and intentionally cheap. Added per-iteration bookkeeping has historically regressed it measurably - benchmark A/B any change to iteration or bitset code.

## See also

- `Engine/Source/Runtime/MassEntity` - the Engine binding above this module (per-world subsystem, processing phases, settings) and home of the deprecated forwarder headers.
- `Engine/Source/Runtime/Mass/MassEngine` - fragment-driven bridges to rendering, physics, and navigation.
- `Engine/Source/Runtime/Mass/MassSignals` - named, frame-coalesced event signalling to entities.
- `Engine/Source/Developer/MassEntityTestSuite` - the automation and stress tests exercising this runtime.
