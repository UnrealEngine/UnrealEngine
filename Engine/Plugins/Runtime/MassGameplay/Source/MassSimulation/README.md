---
name: MassSimulation
purpose: 'World subsystem that drives Mass processing: owns the per-world FMassProcessingPhaseManager, ticks it against the world entity manager, and exposes start/stop/pause, phase events, and dynamic processor registration.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

`UMassSimulationSubsystem` is the per-`UWorld` driver that makes Mass processors actually run: it owns the `FMassProcessingPhaseManager` (from `MassEntity`), binds its tick into the world lifecycle, and drives per-frame entity compaction. It is a thin engine seam; the processing/scheduling model itself lives in `MassEntity`, and entity lifetime belongs to `UMassEntitySubsystem` (the manager is borrowed, not owned).

## Usage Notes

- This is the entry point for *driving* Mass, not for entity data. Depend on it only to hook phase events, register dynamic processors, or observe/control simulation start/pause; for entities/queries depend on `MassEntity`.
- Start is lifecycle-split and asymmetric: game worlds start in `OnWorldBeginPlay` (deferred so net mode is known before the pipeline is built for the right execution flags); editor (non-PIE) worlds start in `PostInitialize` and stop/restart around PIE. Code reacting to start must subscribe to `GetOnSimulationStarted()` rather than assume `Initialize`.
- `GetOnSimulationStarted()` is a `static` delegate (fires for every world, including editor preview); the pause/resume delegates are per-instance. Pick accordingly.
- Pause is deferred and partial: `PauseSimulation`/`ResumeSimulation` take effect on a phase boundary, and while paused phases still transition - only processor execution is suppressed. Do not assume processors stopped the instant `PauseSimulation` returns.
- `mass.SimulationTickingEnabled` gates ticking across all game worlds at runtime; `mass.EntityCompaction` (cvar) and `bEntityCompactionEnabled` (settings) must both be true for compaction to run in `PrePhysics`.
- Per-frame budgets (compaction, actor spawn/destruction time slices, failed-spawn retry) live on `UMassSimulationSettings` (`config = Mass`, section "Mass Simulation"); the `GET_MASSSIMULATION_CONFIG_VALUE` macro is deprecated as of 5.8.

## Testing

No in-tree automation tests. Lifecycle behavior is exercised end-to-end by any Mass-enabled world (editor tick, PIE, cooked game) and the Mass gameplay test projects. The editor-world and game-world start paths are structurally different (see Usage Notes); changes to start/stop/pause sequencing must be validated under both.

## Dependencies

- Publicly depends on `MassEntity`/`MassCore`/`MassCommon` (the phase-manager and base-subsystem types it re-exposes) and `Engine` (it is a `UWorldSubsystem`). The processing model is owned by `MassEntity`; this module is the world-subsystem shell that hosts and drives it.
- `NavigationSystem` is a public dependency not referenced by this module's own source (it re-exports to consumers); do not treat its presence as evidence this module uses it, and do not remove it without checking dependents.
- Editor-only work (PIE start/stop, MassEntitySettings-driven pipeline rebuild) pulls `UnrealEd`/`MassEntityEditor` privately under `bBuildEditor`; keep new editor code behind `WITH_EDITOR` rather than splitting a sibling module.

## Adding new code

- Is it a per-world run-control concern (start/stop/pause, phase-event wiring, dynamic processor registration)? It belongs here, on `UMassSimulationSubsystem`.
- Is it about how processors are scheduled, ordered, or executed within a phase? That is `FMassProcessingPhaseManager` in `MassEntity`, not here - this subsystem only configures and drives it.
- Adding per-frame engine-side maintenance (like compaction)? Hook `OnProcessingPhaseStarted` for the right `EMassProcessingPhase`, gate it on a `UMassSimulationSettings` budget, not a hardcoded cost.
- A new tunable budget/interval? Add a `config` UPROPERTY to `UMassSimulationSettings`, mirroring the existing time-slice fields; do not add a fresh cvar where a setting fits.
- A new lifecycle event handle you registered? Release it through `ReleaseEventHandles` / the `OnReleasingEventHandles` virtual so it is torn down on both `Deinitialize` and `BeginDestroy`.

## See also

- `Engine/Source/Runtime/MassEntity` - owns `FMassProcessingPhaseManager`, `UMassSubsystemBase`, and the processing/phase types this subsystem drives.
