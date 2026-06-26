---
name: MassNavigation
purpose: 'Steering, agent/environment avoidance, and smooth-orientation processors that turn a per-entity move target into a desired velocity for Mass crowd agents, plus the shared obstacle hash grid.'
status: experimental
status_remark: 'lives in the experimental MassAI plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

The movement-shaping layer of the Mass AI navigation stack: the `FMassMoveTargetFragment` contract, steering toward that target (`Steering/`), agent-vs-agent and agent-vs-environment avoidance (`Avoidance/`), smooth orientation (`SmoothOrientation/`), and the `UMassNavigationSubsystem` obstacle hash grid avoidance queries. It computes movement *intent*; it does not generate paths (path producers `MassZoneGraphNavigation`/`MassNavMeshNavigation` write the move target) and does not integrate velocity into transforms (`MassMovement` does).

## Usage Notes

- Behavior is composed onto entities through traits (`UMassObstacleAvoidanceTrait`, `UMassSteeringTrait`, `UMassSmoothOrientationTrait`, `UMassNavigationObstacleTrait`), not by referencing processors directly; tuning lives in the `FMass*Parameters` const-shared fragments those traits hold. Call `GetValidated()` before installing a parameter struct so zero/negative values are floored rather than producing divide-by-zero forces.
- `UMassNavigationSubsystem` owns the dynamic obstacle grid (`FNavigationObstacleHashGrid2D`, a 2-level `THierarchicalHashGrid2D`). Its subsystem trait sets `GameThreadOnly = false, ThreadSafeWrite = false`: processors may read the grid in parallel, but writes (grid add/update/remove) must stay confined to the obstacle-grid processor.
- `FMassMoveTargetFragment` carries replication-aware action state (`CreateNewAction` on the authority, `CreateReplicatedAction` on clients, `CurrentActionID`, server/world start times, `bNetDirty`). Mutating its action fields directly instead of through those calls desyncs clients.
- Several avoidance fragments use `TFixedAllocator` with hard caps (`FMassNavigationEdgesFragment::MaxEdgesCount = 16`, `FMassAvoidanceEntitiesToIgnoreFragment::EntityCount = 4`) and are marked non-trivially-copyable via `TMassFragmentTraits`; overflowing a cap silently drops data rather than growing.
- `UE::MassNavigation` (`MassNavigationUtils.h`) is a header-only inline angle/vector math kit (yaw extraction, angle wrap/lerp, exponential smoothing, miter normals); reach for it before hand-rolling trig in a new processor. Avoidance debug/disable switches are `ai.mass.avoidance.*` cvars (all `ECVF_Cheat`).

## Testing

No in-tree automation tests. Avoidance and steering are continuous force/feedback systems validated by running an agent population and observing emergent behavior (visual logger, `MassAIDebug` gameplay-debugger category), not by unit assertion.

## Dependencies

- Public dependency on `Engine`, `AIModule`, and the Mass movement/LOD/signal/simulation/spawn stack; the `MassMovement` dependency is load-bearing (it shares movement-parameter types and sits between steering and the movement-application stage). Keep the boundary one-directional - do not pull path-generation (ZoneGraph/NavMesh) modules in here; those are downstream consumers that write the move target.
- `UnrealEd`/`EditorFramework` are private and gated on `bCompileAgainstEditor`; keep editor-only code behind that guard. This is otherwise a runtime module.

## Adding new code

- Adding a new agent behavior (a new force or orientation rule)? It is a processor under `Private/` plus a public `FMass*Fragment`/`FMass*Parameters` pair and a `UMassEntityTraitBase` trait so content can opt in. Set `ExecutionOrder` explicitly (steering orders after the `Tasks` group and before `Avoidance`; avoidance runs after `LOD`); do not rely on registration order.
- Adding tuning knobs? Put them on the relevant `FMass*Parameters` const-shared fragment with a `GetValidated()` clamp; use `ai.mass.*` `ECVF_Cheat` cvars only for debug/disable switches.
- Adding spatial queries against dynamic obstacles? Route through `UMassNavigationSubsystem`'s hash grid rather than a second spatial structure, and respect the read-parallel / write-serialized contract.
- Touching `FMassMoveTargetFragment`'s wire state? It is the cross-module/replicated contract with path producers and `MassAIReplication`; coordinate changes rather than adding fields unilaterally.

## Deviations

- `MassNavigationTypes.h` defines `HACK_DISABLE_PATH_CHANGED_ON_LOWER_LOD 1`, suppressing the path-changed/`CurrentLaneChanged` signals on lower LOD. Reason (per the in-file note): a workaround so only LookAt-relevant high/medium-LOD entities pay the signal cost; expected to be removed once LOD signal filtering improves. Named a hack in-source; treat as load-bearing, not dead.

## Performance Expectations

- Processors here run per-agent across large populations every frame; `Execute` is a hot path - no heap allocation, no per-entity virtual dispatch, no subsystem lookups inside the chunk loop. Avoidance is the dominant cost (neighbor queries + pairwise forces); new avoidance work must stay bounded by detection radius and the fixed edge/ignore-list caps, not scan unbounded neighbor sets.

## See also

- `../../../../Runtime/MassGameplay/Source/MassMovement` - consumes the velocities/orientation produced here and integrates them into transforms.
- `../MassZoneGraphNavigation`, `../MassNavMeshNavigation` - sibling path producers that write `FMassMoveTargetFragment`, which this module's steering consumes.
- `../MassAIBehavior` - StateTree tasks that set move targets feeding this module.
