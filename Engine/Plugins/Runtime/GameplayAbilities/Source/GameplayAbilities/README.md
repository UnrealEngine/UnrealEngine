---
name: 'GameplayAbilities'
purpose: 'Framework for granting, activating and replicating gameplay abilities and their side-effects - attributes, tags, effects and cues - on networked Actors'
status: 'production'
status_remark: 'stable and shipped; the GameplayEffectComponent and developer-settings migrations begun in 5.3-5.5 are still in progress'
---

## Purpose

This file is the contributor and consumer reference for the module. End-user documentation for the
system as a whole lives in `../../README.md` at the plugin root, is linked directly from engine code,
and takes community pull requests. Behavioural explanation of the system belongs there, not here.

## Status

- `EGameplayAbilityInstancingPolicy::NonInstanced` was removed in 5.5. `AbilitySystem.Fix.AllowNonInstancedAbilities` (default off) exists only to unblock projects mid-migration; new code must not rely on it.
- Replicated properties on ability instances are deprecated because their replication order relative to ability activation is not guaranteed. `AbilitySystem.DeprecateReplicatedProperties` defaults to warning everywhere except automation, so unattended runs do not resave and invalidate existing assets.
- `UGameplayEffectComponent` is the destination for gameplay effect behaviour. Behaviour needing per-application state stays on `UGameplayEffect` until an equivalent spec-scoped component exists.
- Project configuration is moving to `UGameplayAbilitiesDeveloperSettings`, which is the preferred surface for values. Subclassing `UAbilitySystemGlobals` remains supported for changing behaviour.
- Iris does not yet replicate tag counts through `GameplayTagCountContainerNetSerializer`. `AbilitySystem.Fix.ReplicateTagCountContainerWithIris` defaults to false and the legacy Minimal/Loose container path is used instead, so tag replication behaviour differs between Iris and generic replication.

## Usage Notes

- Put the ability system component on PlayerState for player-controlled actors, and on the Pawn for AI. Pawns are destroyed on death, and attributes, tags and granted abilities normally have to outlive that.
- Two latent Blueprint surfaces exist, and the choice is about lifetime rather than preference. `UAbilityTask` (`Abilities/Tasks/`) is scoped to an executing ability and dies with it. `UAbilityAsync` (`Abilities/Async/`) runs from any Blueprint, is not tied to an ability lifespan, and is kept alive only by the graph that spawned it.
- Gameplay effect components are configured on the effect asset and shared by every application of it, which makes them effectively native-only: the effect flow deliberately exposes callbacks to register against rather than a broad API to override.
- `FScopedServerAbilityRPCBatcher` does nothing unless `ShouldDoServerAbilityRPCBatch` is overridden to return true. Batching changes the order in which the server observes activation and input, so it stays opt-in per project.

## Testing

- Tests live in `Private/Tests/` and register under `System.AbilitySystem.*` via `IMPLEMENT_SIMPLE_AUTOMATION_TEST`.
- Gating is deliberately split. `GameplayEffectTests` and `AbilitySystemComponentTests` are `WITH_EDITOR` because they build tag data tables and spawn test pawns at runtime. The pure-logic tests for prediction keys, tag queries and tag count containers are ungated, and new pure-logic tests should stay that way.
- Activation ordering, prediction and rollback, and replication are not unit tested here; they need a real networked context. Changes to those paths need multi-client validation rather than a new automation test.

## Dependencies

- `GameplayAbilities.Build.cs` is canonical. This section is policy only.
- Editor-only dependencies are `bBuildEditor`-gated inside the runtime module. New editor-facing code belongs in the `GameplayAbilitiesEditor` sibling rather than widening that list.
- `MovieScene` is a public dependency because Sequencer gameplay cue tracks ship as part of the public surface, in `Public/Sequencer/`.
- Iris support is wired unconditionally and its NetSerializers are part of the public surface. Adding a replicated type to this module usually means adding a serializer alongside them.

## Adding new code

- Needed outside the module? `Public/`. Otherwise `Private/`. There is no `Internal/` here; introducing one is a module-layout decision rather than a per-change one.
- Adding a `UGameplayEffectComponent`? It must not hold per-application state, because one instance is shared by every application of the owning effect asset. Carry per-application data on the delegate you register, or on the effect spec.
- Adding a latent Blueprint node? Decide by lifetime first (see `## Usage Notes`), then follow the existing pattern in whichever folder that selects.
- Adding a `UAbilityTask`? Start work in `Activate()` and never in the static factory function, and unregister callbacks in `OnDestroy()` before calling `Super::EndTask()`.
- Adding something that must survive client-side prediction? It has to participate in `FPredictionKey` explicitly; nothing is rolled back on its behalf.

## Deviations

- `NumIncludedBytesPerUnityCPPOverride = 491520` in `GameplayAbilities.Build.cs`. Reason: tuned with UBT `ProfileUnitySizes`; this module's translation units are large enough that the default unity size costs compile time.
- `UGameplayEffectComponent` is declared `Const` and `Within=GameplayEffect`. Reason: components are asset-scoped configuration rather than runtime objects, and `Const` makes the no-per-application-state rule visible to the compiler instead of only to reviewers.

## Performance Expectations

- Gameplay cue delivery is throttled by the network layer under load. `AbilitySystem.GameplayCueCheckForTooManyRPCs` warns when that happens; cue-heavy features should be measured against it rather than assuming every cue arrives.

## See also

- `../GameplayAbilitiesEditor` - sibling module owning asset tooling and ability blueprint compilation.
- `../../../../../Source/Runtime/GameplayTasks` - `UAbilityTask` derives from `UGameplayTask`; task lifetime and ownership rules are defined there.
- `../../README.md` - end-user documentation for the system, referenced directly from engine code.
