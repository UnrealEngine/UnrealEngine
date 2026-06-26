---
name: MassAIDebug
purpose: 'The "Mass" GameplayDebugger category and a StateTree debug processor that visualize live MassAI entity state (navigation, steering, avoidance, look-at, SmartObjects, StateTree) for a picked entity.'
status: experimental
status_remark: 'experimental MassAI plugin; tooling compiled out of shipping/test via WITH_GAMEPLAY_DEBUGGER && WITH_MASSGAMEPLAY_DEBUG'
---

## Purpose

Two debug surfaces:

- `FGameplayDebuggerCategory_Mass` (registered as category `"Mass"`): entity picking under the crosshair, near-entity overviews, and per-system readouts read from MassAI fragments and subsystems.
- `UMassDebugStateTreeProcessor`: a `Behavior`-group processor that, for the selected or `mass.debug`-ranged entity, feeds StateTree active-state info to `UMassDebuggerSubsystem` and visual-logs it.

This module is the consumer end of the `UMassDebuggerSubsystem` shape/selection sink populated by `MassGameplayDebug`.

## Usage Notes

- The GameplayDebugger category and its registration compile only under `WITH_GAMEPLAY_DEBUGGER && WITH_MASSGAMEPLAY_DEBUG` (the latter owned by `MassCommon`, off in shipping/test); outside those builds the module registers nothing. `UMassDebugStateTreeProcessor` itself always links, but its `Execute` body is gated by `WITH_MASSGAMEPLAY_DEBUG` and no-ops otherwise.
- The category self-registers in `StartupModule` (`EnabledInGameAndSimulate`) and has no public C++ API; interact with it through the GameplayDebugger HUD and the `gdt.mass.*` console commands (broadcast to the active replicator's category instance). `IMassAIDebugModule` is a bare load/availability shim with nothing to extend.
- The category is client-server aware: input and most data are `Replicated`, entity picking is handled on authority, and a local-toggle (`gdt.mass.ToggleDebugLocalEntityManager`) switches the view between the local and replicated `FMassEntityManager`. Changes to the collect/draw split must preserve which side owns picking.
- `UMassDebugStateTreeProcessor` early-outs unless an entity is selected via `UE::Mass::Debug`; it forces `bRequiresGameThreadExecution = true` (it writes `UMassDebuggerSubsystem`) and runs in the `Behavior` group after `MassStateTreeProcessor`. It only writes to the visual logger and the debugger subsystem; it never mutates simulation state.

## Testing

No in-tree automation tests. Both surfaces are validated visually: pick an entity in PIE with the GameplayDebugger `Mass` category active and confirm the per-system readouts and StateTree state line render. Any fragment/subsystem read added here must be checked live, since nothing exercises these paths headless.

## Dependencies

- The public dependency list is wide (navigation, steering, avoidance, SmartObjects, LOD, representation, StateTree, replication, look-at) because the category reads each system's fragments to display them. Keep all consumption read-only: this is a debug leaf that nothing in the MassAI runtime should depend on, so it can be cut from shipping wholesale.
- Editor-only deps (`UnrealEd` private, `MassEntityEditor` public) are gated on `bBuildEditor`; keep editor-only code behind that gate.

## Adding new code

- Visualizing another MassAI system? Add a fragment read and a draw branch inside `FGameplayDebuggerCategory_Mass` (`CollectData` to gather/replicate, `DrawData`/`AddShape`/`AddTextLine` to render), behind a `bShow*` toggle wired to a `gdt.mass.*` command. Keep it inside the `WITH_GAMEPLAY_DEBUGGER && WITH_MASSGAMEPLAY_DEBUG` guard.
- Need per-entity debug data computed each frame on the game thread? It belongs in `UMassDebugStateTreeProcessor` (or a sibling) feeding `UMassDebuggerSubsystem`, keeping `bRequiresGameThreadExecution = true`, not in `CollectData`.
- Does the code change simulation, gameplay, or shipping behavior? Then it does not belong here; this module must remain a debug-only leaf.

## See also

- `Engine/Plugins/Runtime/MassGameplay/Source/MassGameplayDebug` - owns `UMassDebuggerSubsystem` and the `EMassEntityDebugShape`/`ForEachShape` contract this category drains.
- `Engine/Plugins/Runtime/MassGameplay/Source/MassCommon` - owns the `WITH_MASSGAMEPLAY_DEBUG` macro that gates this module.
- `Engine/Source/Runtime/MassEntity` - the `UE::Mass::Debug` entity-range selection (`mass.debug.*`) this module reads to decide which entities to draw.
