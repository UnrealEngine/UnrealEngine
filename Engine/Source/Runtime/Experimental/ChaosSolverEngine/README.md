---
name: 'ChaosSolverEngine'
purpose: 'Engine-layer UObject/AActor wrappers and gameplay glue over the engine-agnostic Chaos solver: the placeable solver actor, physics-event dispatch to gameplay, and the Chaos Visual Debugger <-> Engine bridge.'
status: 'production'
status_remark: 'lives under Runtime/Experimental/ for historical reasons; not an experimental module'
---

## Purpose

This is the `Engine`-dependent layer over the lower-level, `Engine`-agnostic Chaos solver modules. It exists so solver functionality can touch `AActor`/`UActorComponent`/`UWorld`, which the core Chaos modules deliberately cannot. Four largely independent surfaces live here:

- `AChaosSolverActor` — places a dedicated Chaos solver in a level. This actor should be considered experimental
- `UChaosGameplayEventDispatcher` / `UChaosEventListenerComponent` — turn physics-thread collision/break/removal/crumbling events into game-thread gameplay notifies.
- `FChaosVDEngineEditorBridge` — lets the `Engine`-agnostic ChaosVD runtime perform engine-side work it cannot reach directly.

## Status

Production, with the exception of AChaosSolverActor which isn't fully integrated into the physics systems.

## Usage Notes

- To receive physics gameplay events in new code, register an object implementing `IChaosNotifyHandlerInterface` with `UChaosGameplayEventDispatcher`. The parallel legacy path (`FCollisionNotifyInfo` / `PendingCollisionNotifies`) exists only for classic `UPrimitiveComponent` hit notifies and should not be extended.

## Testing

- This module has no in-tree automated tests. Chaos solver correctness is covered by the `HeadlessChaos` and `ChaosPhysicsTests` low-level test targets;

## Dependencies

- The public dependency on `Engine` is the module's whole reason to exist. Anything that must remain usable without `Engine` (cook/server-only, or loaded before `Engine`) belongs in the lower-level Chaos modules, not here.

## Adding new code

- Editor-only Chaos-solver tooling (factories, asset definitions, details customizations)? Does **not** go here — it lives in the sibling `ChaosSolverEditor` module (`Engine/Plugins/Experimental/ChaosSolverPlugin`).
- A new physics -> gameplay event type? Add it to `UChaosGameplayEventDispatcher` alongside the existing collision/break/removal/crumbling handlers, and route recipients through `IChaosNotifyHandlerInterface`, not the legacy notify path.
- New ChaosVD bridging? Extend `FChaosVDEngineEditorBridge` (over `TraceBasedDebuggers::FEngineEditorBridge`); do not revive the deprecated `FChaosVDRemoteSessionsManager` machinery.

## Deviations

- `bAllowUETypesInNamespaces = true` in `ChaosSolverEngine.Build.cs`. Reason: the CVD bridge declares UE reflection constructs (delegates, deprecated CVD types) inside `Chaos::VD` and adjacent namespaces, which UHT otherwise rejects.

## See also

- `Engine/Plugins/Experimental/ChaosSolverPlugin/Source/ChaosSolverEditor` — sibling editor module: factories and asset definition for the solver actor and the `UChaosSolver` asset.
- `Engine/Source/Runtime/Experimental/ChaosVisualDebugger` (`ChaosVDRuntime`) — the CVD runtime and data types this module's bridge serves.
- `Engine/Source/Runtime/Experimental/TraceBasedDebuggers` — the framework the CVD bridge now extends and the destination of the deprecated `FChaosVD*` session types.
- `Engine/Source/Runtime/Experimental/GeometryCollectionEngine` — primary source of the break/removal/crumbling events consumed via `UChaosGameplayEventDispatcher`.
