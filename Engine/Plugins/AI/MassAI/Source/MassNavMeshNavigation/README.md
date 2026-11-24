---
name: MassNavMeshNavigation
purpose: 'Mass runtime fragments, trait, and processors that drive entity movement along a navmesh-derived FNavCorridor, feeding the move target and avoidance edges.'
status: experimental
status_remark: 'lives in the experimental MassAI plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

One of two interchangeable Mass navigation backends in this plugin (the other is the sibling `MassZoneGraphNavigation`). This one follows standard engine navmesh paths via `FNavigationPath`/`FNavCorridor`. It is the *consumer* half: path requests, corridor construction, and `FMassNavMeshShortPathFragment::RequestShortPath` calls live in the StateTree tasks under `MassAIBehavior` (`MassNavMeshPathFollowTask`, `MassNavMeshStandTask`, `MassNavMeshAnimateTask`); this module owns only the per-frame path-following and the data fragments.

## Usage Notes

- Add `UMassNavMeshNavigationTrait` to an entity for the navmesh navigation fragments; it `RequireFragment`s `FMassMoveTargetFragment` (it does not provide it), so a movement trait supplying the move target must be on the same template.
- The full navmesh path lives in `FMassNavMeshCachedPathFragment`; the processors follow `FMassNavMeshShortPathFragment`, a fixed `MaxPoints = 8` window re-filled from the corridor. The module never queries the navmesh itself - that is the caller's job.
- `UMassNavMeshPathFollowProcessor` runs in the `Tasks` group and before the `Avoidance` group; `UMassNavMeshNavigationBoundaryProcessor` is not anchored to a group (it auto-registers with processing phases) and also runs before `Avoidance`, writing `FMassNavigationEdgesFragment` (owned by `MassNavigation`) so avoidance treats corridor walls as obstacles. That fragment must be on the entity for boundary output to land.
- `UE::MassNavigation::ActivateActionStand`/`ActivateActionAnimate` (`MassNavMeshNavigationUtils.h`) are the entry points for putting a following entity into a non-moving action; they live in the shared `UE::MassNavigation` namespace (also used by `MassNavigation`/`MassZoneGraphNavigation`), so keep new names from colliding.
- Experimental: add `UMassNavigationUserTrait` with `bRequestNavigation` set to make every entity of the template a navigation invoker, the Mass counterpart of `UNavigationInvokerComponent`. It `RequireFragment`s `FTransformFragment` (it does not provide it), so a trait supplying the transform must be on the same template. `UMassNavigationInvokerProcessor` hands the entity locations to `UNavigationSystemV1::SetRawInvokers` every frame while the navigation system reports `IsActiveTilesGenerationEnabled()`, and drops its set otherwise. Each entity adds one record and `ARecastNavMesh::UpdateActiveTiles` visits every record, so the cost grows with the entity count; nothing merges overlapping records.

## Testing

`../MassAITestSuite/Private/MassNavMeshPathTest.cpp` holds the `System.Mass.Navigation.NavMesh.*` automation tests. They call `FMassNavMeshShortPathFragment::RequestShortPath` and the path helpers in `MassNavMeshNavigationUtils.h` on hand-built corridors. No test runs the processors; that behavior is exercised end-to-end through the `MassAIBehavior` navmesh StateTree tasks and validated visually via the `LogMassNavMeshNavigation` visual-logger channel (gated on `WITH_MASSGAMEPLAY_DEBUG` and per-entity debug selection).

## Dependencies

- `NavCorridor` is the defining external dependency: short paths are copied out of `FNavCorridor::Portals`. It also depends on `AIModule` (`FNavigationPath`), `NavigationSystem` (`UNavigationSystemV1::SetRawInvokers` and `FNavigationInvokerRaw`, used by the invoker processor) and the shared `MassNavigation` module (`FMassMoveTargetFragment`, `FMassNavigationEdgesFragment`). It must stay free of any StateTree dependency - path orchestration lives one layer up in `MassAIBehavior`, and reversing that would create a cycle.

## Adding new code

- Building or repairing a corridor / navmesh path? It does not belong here - add it to the `MassAIBehavior` tasks that own pathfinding and call `RequestShortPath`. This module consumes the cached path.
- Adding ZoneGraph- rather than navmesh-based following? Wrong module - see `MassZoneGraphNavigation`. The two are parallel backends feeding the same move-target/avoidance surface and should not cross-depend.
- Adding path data that holds a smart pointer or other non-POD? Put it on `FMassNavMeshCachedPathFragment` (which holds `FNavPathSharedPtr`/`TSharedPtr<FNavCorridor>` and opts into `AuthorAcceptsItsNotTriviallyCopyable`); keep `FMassNavMeshShortPathFragment` a small POD sliding window.
- Adding an action helper (stand/animate style)? Extend the `UE::MassNavigation` namespace in `MassNavMeshNavigationUtils.h` so the `MassAIBehavior` tasks can call it, mirroring the existing contract.

## See also

- `../MassZoneGraphNavigation` - sibling ZoneGraph-vs-navmesh backend; same move-target/avoidance contract, different path source.
- `../MassNavigation` - owns `FMassMoveTargetFragment`, `FMassNavigationEdgesFragment`, and the avoidance/steering processors this module feeds.
- `../MassAIBehavior` - StateTree tasks that build the corridor and request short paths this module consumes.
