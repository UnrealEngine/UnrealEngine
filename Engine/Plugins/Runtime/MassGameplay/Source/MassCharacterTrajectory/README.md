---
name: MassCharacterTrajectory
purpose: 'Generates a per-entity PoseSearch-format motion trajectory (history + prediction) for Mass entities to drive motion-matching animation, and optionally makes that trajectory the entity movement authority.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

Two opt-in surfaces, both trait-driven:

- Generation (`UCharacterTrajectoryTrait`): records `FCharacterTrajectoryFragment` (a PoseSearch `FTransformTrajectory`) each frame, consumable by motion-matching anim graphs.
- Movement (`UCharacterTrajectoryMovementTrait`): writes the generated trajectory back onto `FTransformFragment`, making the trajectory the sole movement authority (it also adds `FMassCustomMovementTag` to disable the default/spring apply-movement processors, and requires the generation trait).

## Usage Notes

- The trajectory uses the PoseSearch sample layout: `NumHistorySamples` past samples, the current-at-`DeltaTime` sample at index `NumHistorySamples`, then `NumPredictionSamples` future samples. Read via `FTransformTrajectory`/the PoseSearch library rather than assuming `[0]` is "now".
- Generation is split across two mutually exclusive processors selected by entity composition: `USpringMovementToCharacterTrajectoryProcessor` matches entities with `FSpringMovementRuntime` (spring-smoothed prediction); `UMovementToCharacterTrajectoryProcessor` matches those without (constant-velocity extrapolation). A third generation path must keep the population partitioned, or an entity gets a trajectory written twice.
- Trajectory is recorded in mesh space: each processor composes `Offset * MeshRelativeTransform`. `MeshRelativeTransform` is seeded from a `USkeletalMeshComponent` at spawn; in actorless contexts set `FCharacterTrajectoryParameters::Offset` instead, since the mesh-to-world offset cannot be deduced.
- Generation must run before the `Movement` group so it reads the start-of-frame `FTransformFragment`; this ordering is contractual (changing it desyncs history samples from the transform they record).
- `FCharacterTrajectoryParameters` is a const shared fragment: all entities sharing a trait instance share one sampling configuration; per-entity sample counts are not supported.

## Testing

No in-tree automation tests. Behavior is validated end-to-end through motion-matching content (the real consumer) and visually via the `Mass.CharacterTrajectory.Debug.*` cvars, which exist only when `ENABLE_POSE_TRAJECTORY_DEBUG_DRAW` is set.

## Dependencies

- `PoseSearch` is a public dependency, not an implementation detail: `FCharacterTrajectoryFragment` embeds `FTransformTrajectory` and sampling goes through `UPoseSearchTrajectoryLibrary`. A consumer here transitively takes the PoseSearch sample format; do not try to demote it to private.
- Spring types (`FSpringMovementRuntime`/`FSpringMovementSettings`) and the `SpringMovement`/`Movement`/`ApplyForces` group names come from the public `MassMovement` dependency. `MassSpawner` is listed private but is unused - do not build on it.

## Adding new code

- Adding another trajectory source? Add a generation processor in the `CharacterTrajectoryGeneration` group writing `FCharacterTrajectoryFragment`, with a query disjoint from the existing two; it must emit the same sample layout (history / current-at-`DeltaTime` / prediction).
- Adding per-entity tunable state? Choose between the const shared `FCharacterTrajectoryParameters` (shared config) and the per-entity `FCharacterTrajectoryFragment`; config that must vary per entity does not belong on the shared fragment.
- New processors go in one of the declared `UE::Mass::ProcessorGroupNames` ordering groups; the collision group is a declared, currently-empty insertion point between generation and movement - use it rather than wedging collision logic into a generation processor.
- Debug-only work? Extend `UCharacterTrajectoryDebugProcessor` and gate on `ENABLE_POSE_TRAJECTORY_DEBUG_DRAW`; the class cannot be `#if`-compiled out (it is a `UCLASS`), so when the macro is off it sets `ExecutionFlags = None` instead.

## Deviations

- `UCharacterTrajectoryDebugProcessor` is always registered but inert (`ExecutionFlags = None`) when debug drawing is disabled, rather than compiled out. Reason: a `UMassProcessor` is a `UCLASS` discovered by reflection and cannot be conditionally compiled.
- `FCharacterTrajectoryFragment` opts into `TMassFragmentTraits<...>::AuthorAcceptsItsNotTriviallyCopyable` because it holds an `FTransformTrajectory` (a `TArray`); intentional, not an oversight.

## See also

- `../MassMovement/README.md` - supplies the spring runtime/settings, the movement processor groups this module orders against, and the default movement processors it suppresses.
- `Engine/Plugins/Animation/PoseSearch` - owner of `FTransformTrajectory` and the sampling library; defines the sample-layout contract this module produces.
