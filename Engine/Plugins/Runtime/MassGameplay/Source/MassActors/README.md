---
name: MassActors
purpose: 'Bridges Mass entities and AActors: the entity<->actor handle map, actor-backed agents and puppets, pooled/time-sliced actor spawning, and component<->fragment translators.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

Several distinct surfaces share this module because all straddle the actor/entity boundary:

- `UMassActorSubsystem` / `FMassActorManager` - the bidirectional entity<->`FMassEntityHandle` map; `FMassActorFragment` / `FMassActorInstanceFragment` store the actor side on the entity.
- `UMassActorSpawnerSubsystem` - priority-ordered, time-sliced, pooled actor spawning and deferred destruction.
- `UMassAgentSubsystem` / `UMassAgentComponent` - lifecycle for an actor that owns an entity, and for a "puppet" actor representing an existing (possibly replicated) entity.
- Translators (`Translators/`) and `UMassAgentSyncTrait` subclasses - copy capsule/transform/velocity/movement data between actor components and fragments.

## Status

`UMassAgentSubsystem`'s NetID<->entity binding moved off a direct `UMassReplicationSubsystem` dependency onto the backend-neutral `UMassNetworkSubsystem` (`OnEntityBound`/`OnEntityUnbound`). The `ReplicationSubsystem` property is deprecated (`UE_DEPRECATED_FORGAME(5.9)`) and the private `MassReplication` dependency is slated for removal after 5.9; do not write new code against `UMassReplicationSubsystem` here.

## Usage Notes

- Reach the entity<->actor map through `UMassActorSubsystem`; `FMassActorManager` is the `TSharedFromThis` implementation it forwards to, kept separate so non-`UObject` Mass code can hold the map directly.
- `FMassActorFragment` mutation comes in two flavors: `SetAndUpdateHandleMap`/`ResetAndUpdateHandleMap` keep the subsystem's reverse map consistent (game-thread); `SetNoHandleMapUpdate`/`ResetNoHandleMapUpdate` skip it so the update can be deferred via a Mass command from a worker thread - the caller then owns the map fix-up.
- `FMassActorFragment::Get`/`GetMutable` default to `EActorAccess::OnlyWhenAlive`; pass `IncludePendingKill`/`IncludeUnreachable` only in teardown paths observing an actor mid-destruction.
- `TMassExternalSubsystemTraits<UMassActorSubsystem>` declares `GameThreadOnly = false` (reads allowed off worker threads) but not `ThreadSafeWrite`; map access is guarded by an `FMTAccessDetector`, so a parallel write asserts.
- Spawning is asynchronous and budgeted: `RequestActorSpawn` queues any `FMassActorSpawnRequest`-derived struct (type-erased as `FInstancedStruct`, retrieved via `GetSpawnRequest<T>`); the subsystem drains under a time slice on PrePhysics. A request without a post-spawn delegate is the caller's to `RemoveActorSpawnRequest`.
- Actor pooling is gated at runtime by `mass.spawning.actorpooling` (deprecated alias `ai.mass.actorpooling`); pooled actors should implement `IMassActorPoolableInterface` (`CanBePooled`/`PrepareForPooling`/`PrepareForGame`).
- `UMassAgentComponent`'s `EAgentComponentState` machine is consistency-checked at runtime; `mass.debug.BreakOnFailedAgentCheck` turns those checks into `check` failures.

## Testing

No in-tree automation tests. Behavior is exercised end-to-end through Mass gameplay/sample content; the actor<->entity map lifecycle and the agent/puppet state machine are the highest-risk, un-unit-covered areas - validate under PIE with replicated puppets.

## Dependencies

- `MassReplication` is a private dependency kept solely for the deprecated `ReplicationSubsystem` property (see `## Status`). Route new network coupling through the public `MassNetwork` dependency (`UMassNetworkSubsystem`) instead.
- `UnrealEd`/`EditorFramework` are private and `bBuildEditor`-only; keep editor-only agent-component code (`PostEditChangeProperty`, editor auto-register) behind `WITH_EDITOR` rather than splitting a sibling module.

## Adding new code

- Adding actor<->fragment data sync? It is a translator: add a `UMassTranslator` + wrapper fragment under `Translators/`, exposed through a `UMassAgentSyncTrait` subclass with the right `EMassTranslationDirection`. Do not bake per-frame component reads into a subsystem.
- Adding spawn behavior (selection, priority, pool policy)? Subclass `UMassActorSpawnerSubsystem` and override the virtual hooks (`GetNextRequestToSpawn`, `SpawnOrRetrieveFromPool`, `SpawnActor`, `ReleaseActorToPool`). Per-request data goes in an `FMassActorSpawnRequest` subclass, not new subsystem members.
- Adding agent lifecycle state? Extend `EAgentComponentState` and route every transition through `UMassAgentComponent::SwitchToState`; keep the consistency check honest. Confirm whether you are touching the entity-spawn or the puppet flow - they are distinct.
- Need NetID<->entity association? Subscribe to `UMassNetworkSubsystem`, not a concrete replication subsystem.

## Deviations

- `FMassActorInstanceFragment` opts out of trivial-copyability via `TMassFragmentTraits<...>::AuthorAcceptsItsNotTriviallyCopyable` because it holds a non-trivially-copyable `FActorInstanceHandle`. Preserve the trait if you change its members.
- `FMassActorFragment`/`FMassGuidFragment` derive from `FObjectWrapperFragment` (not plain `FMassFragment`) so Mass recognizes them as holding object references.

## See also

- `../MassNetwork` - `UMassNetworkSubsystem`, the NetID<->entity coordinator this module now binds to.
- `../MassSpawner` - `UMassSpawnerSubsystem` (entity spawning) and the `UMassTranslator`/trait base types; distinct from this module's actor spawner.
- `../MassRepresentation` - higher-level system that spawns/despawns actors for visualized entities, a primary producer of `FMassActorFragment` associations.
