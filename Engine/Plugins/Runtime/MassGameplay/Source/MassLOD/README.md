---
name: MassLOD
purpose: 'Templated, viewer-driven LOD toolkit for Mass: collect per-entity distance/frustum data, bucket entities into discrete LOD levels and visibility, and drive variable tick rates - plus the viewer registry that feeds it.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

Two surfaces. First, three header-only class templates - `TMassLODCollector`, `TMassLODCalculator`, `TMassLODTickRateController` - that other modules instantiate inside their own processors, each parameterized on an `FLODLogic` traits struct whose compile-time bools (`bStoreInfoPerViewer`, `bDoVisibilityLogic`, `bCalculateLODSignificance`, `bLocalViewersOnly`, ...) gate which work runs and which fragment members are touched. Second, `UMassLODSubsystem` / `FMassViewerHandle`, the per-world registry of viewers (player controllers, streaming sources, registered actors, editor viewports) that all LOD is measured against. The module ships only the simulation-LOD path (`UMassSimulationLODProcessor`) and the generic collectors as concrete processors; representation/replication LOD reuse the templates from their own modules.

## Usage Notes

- Consumers supply their own viewer-info/LOD/per-viewer fragments; the templates only constrain the member *shape*, documented as commented reference layouts in `MassLODLogic.h`. The collector and calculator must share the same `FLODLogic` type - a calculator expecting frustum distances from a distance-only collector reads stale `FLT_MAX`.
- Processor ordering is contractual: collectors run in group `LODCollector`, LOD processors in group `LOD` which executes after `LODCollector` (`UE::Mass::ProcessorGroupNames`). Anything reading LOD fragments must order after the `LOD` group.
- `UMassLODCollectorProcessor` sets `bAutoRegisterWithProcessingPhases = false` (it is meant to be slotted by a higher-level config), whereas the distance collector auto-registers; the two are selected per-entity by the `FMassCollectLODViewerInfoTag` vs `FMassCollectDistanceLODViewerInfoTag` tag.
- `UMassLODSubsystem` viewer gathering is `config = Mass` driven (`bGatherPlayerControllers`, `bGatherStreamingSources`, `bAllowNonPlayerViewerActors`, `bUsePlayerPawnLocationInsteadOfCamera`) plus the `mass.LODSubsystem.IncludeAllPlayerControllers` cvar. Pawn-location mode is distance-only and inaccurate under frustum LOD.
- Chunk fragments (`FMassVariableTickChunkFragment`, `FMassVisualizationChunkFragment`) enforce write-once on `LOD`/`Visibility` via `checkf`; their `*ForChunk` helpers define the default-when-absent behavior consumers rely on (no chunk fragment means "tick every frame").

## Testing

No in-tree automation tests. The templates are exercised end-to-end by the modules that instantiate them (representation, replication, simulation LOD) and by crowd sample content. Changes to the bucketing/tick-rate math or the conditional-accessor machinery in `MassLODLogic.h` are validated only downstream.

## Dependencies

- `AIModule` is a declared public dependency with no referencing symbol in this module; treat it as legacy/removable rather than load-bearing, and do not add code depending on it. (Streaming-source viewers come from `Engine`'s WorldPartition, not AIModule.)
- `UnrealEd` is private and `bBuildEditor`-only (editor-viewport viewers). Keep editor-viewport code behind `WITH_EDITOR`; no editor types in `Public/`.

## Adding new code

- Adding a new LOD *behavior* (visibility, per-viewer counts, significance)? Extend the `FLODLogic` traits contract and gate it with a conditional accessor (`DECLARE_CONDITIONAL_MEMBER_ACCESSORS`), so modules not opting in pay nothing. Do not branch on a runtime bool in the inner per-entity loop.
- Adding a new discrete LOD level or visibility state? `EMassLOD::Type` is a namespaced `UENUM` (not `enum class`); keep `Max` last (it doubles as array extent/sentinel) and update the per-LOD color/tag tables in lockstep.
- Is the helper a reusable template other modules instantiate? It belongs in `Public/` as a header-only template; a concrete processor/fragment used only here goes in `Private/` or `MassLODFragments.h`. There is no `Internal/`.
- New work measured against viewers? Source viewer state through `UMassLODSubsystem`, never by walking `APlayerController` lists directly.

## Deviations

- `EMassLOD` is a plain namespaced `UENUM` rather than `enum class`. Reason (stated at the declaration): LOD values are used in heavy arithmetic and as array indices; `enum class` would force casts throughout the hot path.
- Conditional fragment members are reached through macro-generated `TEnableIf` accessor pairs (`DECLARE_CONDITIONAL_MEMBER_ACCESSORS`) rather than `if constexpr` at each call site. Reason: a single template body must compile (and no-op) even when the supplied fragment type lacks that member, which a member-access `if constexpr` cannot express.

## Performance Expectations

- The collector/calculator inner loops run once per entity per viewer every (LOD-)frame for opted-in archetypes; they are a hot path. No heap allocation, no virtual dispatch, no per-entity branching that a logic-struct trait could resolve at compile time. Per-viewer `TArray` storage is gated behind `bStoreInfoPerViewer`; frustum data is built only when `bDoVisibilityLogic` is set.

## See also

- `../MassRepresentation` - primary consumer; instantiates the templates for actor/ISM visualization LOD.
- `../MassReplication` - consumer; instantiates the templates to drive net-relevancy LOD.
- `../MassSimulation` - owns the processing phases/groups the collectors order against.
