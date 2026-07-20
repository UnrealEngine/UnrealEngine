---
name: MassEntity
purpose: 'Core Mass ECS runtime: entity/archetype storage, fragment & tag composition, queries, processors/observers, entity relations, and the deferred command buffer.'
status: production
status_remark: 'foundational types being extracted into MassCore; concurrent storage becoming mandatory'
---

## Status

Foundational element/handle/trait vocabulary and their headers have moved to the `MassCore` module under a `Mass/` prefix (e.g. `MassEntityHandle.h` -> `Mass/EntityHandle.h`). The old `Public/` headers remain only as `UE_DEPRECATED_HEADER` forwarders (deprecated across 5.8-5.9). New code includes the `Mass/`-prefixed MassCore header and depends on `MassCore`, not the shim.

Single-threaded entity storage is being removed. `REQUESTED_MASS_CONCURRENT_RESERVE` / `WITH_MASS_CONCURRENT_RESERVE` are deprecated (5.8); `FConcurrentEntityStorage` (via `IEntityStorageInterface`) is the destination. `REQUESTED_MASS_CONCURRENT_RESERVE=0` (which selects `FSingleThreadedEntityStorage`) will be ignored in a future release, and `WITH_MASS_CONCURRENT_RESERVE` is already forced on whenever `WITH_EDITOR` (the editor does not support single-threaded storage). New code must not assume single-threaded storage.

## Usage Notes

- Gameplay code reaches the per-`UWorld` manager via `UMassEntitySubsystem::GetMutableEntityManager()`, not by constructing `FMassEntityManager` directly. A hand-built manager must be held by `TSharedRef`/`TSharedPtr` (it derives `TSharedFromThis` and is an `FGCObject`) and have `Initialize()` called before use.
- Prefer deferred mutation: structural changes (add/remove fragments, destroy, spawn) during processing go through the command buffer (`FMassEntityManager::Defer()`, `FMassCommandBuffer`). Synchronous mutators exist but are unsafe to call mid-iteration.
- A command buffer is single-producer: commands may only be pushed from its owning thread and never while it is flushing (both enforced by checks).
- `Internal/MassArchetypeData.h` exposes archetype/chunk storage internals for tightly-coupled callers (e.g. the test suite); it is not a general extension surface.
- Much of the manager and command path is AutoRTFM-aware (open regions, on-abort handlers, transactionally-safe locks); code on these paths must preserve transactional safety.

## Testing

- Tests live in the separate `MassEntityTestSuite` developer module (`Engine/Source/Developer/MassEntityTestSuite`), `DynamicallyLoadedModuleNames`-loaded only when `Target.bBuildDeveloperTools`; this runtime module carries no test dependency in shipping.
- Coverage is authored as UE Automation across that suite's `Private/` tree, with focused coverage and stress tests under `Private/Coverage/` and `Private/StressTests/`.

## Dependencies

- This module sits at the bottom of the gameplay Mass stack; a new public dependency widens the surface for every Mass consumer - add deliberately, and never depend on a gameplay/AI Mass module. `MassCore` below it is the correct home for gameplay-agnostic vocabulary types.
- `UnrealEd`/`EditorSubsystem` are private and gated on `bBuildEditor || bCompileAgainstEditor`; editor-only code must stay behind that gate rather than splitting a module (this ships a single runtime binary across configurations).

## Adding new code

- Is it a foundational, gameplay-agnostic element/handle/trait type? It belongs in `MassCore` (under `Public/Mass/`), not here - this module is being thinned toward entity/archetype/query/processor/relation mechanics. (The `FMassTag`/`FMassFragment` bitset registry in `MassBitSetRegistry.h` stays here.)
- Is it gameplay-facing (movement, LOD, representation, spawning)? It belongs in a `MassGameplay`/`MassAI` module, never here.
- Visible to other modules -> `Public/`. Implementation-only -> `Private/`. Storage internals a specific caller needs -> `Internal/`, matching `MassArchetypeData.h`.
- Adding entity-mutation API? Provide it on the command-buffer path and check whether it must be safe during processing (it usually must).
- Touching entity storage? Target `IEntityStorageInterface`/`FConcurrentEntityStorage`; do not add code that only works on the single-threaded path.
- Debug-only instrumentation goes behind `WITH_MASSENTITY_DEBUG`; trace points behind the Mass trace macros.

## Deviations

- `FMassEntityManager` is a `TSharedFromThis` `FGCObject` struct, not a `UObject`, fronted by a thin `UMassEntitySubsystem` for world hosting. Reason: the manager must be usable and outlive subsystem lifetime rules outside a `UWorld`; the subsystem only provides the default per-world instance.

## Performance Expectations

- `FMassEntityQuery::ForEachEntityChunk` and the processor execution path are the framework hot loop; archetype matching is cached and intentionally cheap. Optimizations that remove per-iteration work pay off here; added protective bookkeeping has historically regressed it.
- Structural changes are expected to batch through the command buffer, not mutate per-entity during iteration.

## See also

- `Engine/Source/Runtime/Mass/MassCore` - foundational Mass vocabulary types (handles, element types, archetype groups); destination of the headers being extracted from this module.
- `Engine/Source/Developer/MassEntityTestSuite` - the automation/stress tests for this module.
