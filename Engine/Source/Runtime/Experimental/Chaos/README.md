---
name: 'Chaos'
purpose: 'The engine physics runtime: rigid-body, cloth/soft-body and deformable simulation, collision detection, constraint solving and the game-thread/physics-thread scene infrastructure.'
status: 'production'
---

## Status

The module ships as the engine's physics backend; the `Experimental/` source path is historical and does not reflect its maturity.

## Usage Notes

- Most gameplay and engine code should go through the higher-level physics interface in `PhysicsCore`/`Engine` (`UPhysicsSettings`, `UBodySetup`, the `FPhysicsInterface` façade), not depend on `Chaos` directly. Depend on this module only when you need solver-level types.
- Game-thread code mutates particle/constraint state by pushing it to the physics thread implicitly through `FChaosMarshallingManager` by writing to the game-thread particle, not by writing physics-thread handles directly.
- Reads/writes to data on the game thread (particles, scene-queries) must take the scene lock in `Public/Framework/Threading.h` (FPhysSceneLock/FPhysicsSceneGuardScopedWrite/FPhysicsSceneGuardScopedRead).

## Testing

- The standalone targets `HeadlessChaos` and `ChaosPhysicsTests` implement the tests for all physics modules.
- A change to solver, collision or constraint logic will not be covered by anything in this module; validate it against the test programs.

## Dependencies

- `PhysicsCore` is deliberately an include-path-only dependency (`PrivateIncludePathModuleNames`), present solely so `ChaosEngineInterface.h` resolves. It must never become a link/module dependency — `PhysicsCore` sits above Chaos and a hard edge would be circular.
- Low-level math and geometry primitives belong in `ChaosCore`, not here;
- Many modules including engine depend on Chaos - this module should never depend on higher-level modules to avoid circular references

## Adding new code

- Is it a low-level math/geometry/spatial primitive rather than simulation logic? → it belongs in `ChaosCore`, not `Chaos`.
- GeometryCollection/Destruction code should go to GeometryCollectionEngine where possible

## Deviations

- `NumIncludedBytesPerUnityCPPOverride = 192 KiB`, half the engine default. Reason: the module's translation units are large and heavily templated, and the default unity blob size drives peak compiler memory and rebuild cost too high.
- `UnsafeTypeCastWarningLevel = Error` in `Chaos.Build.cs`, stricter than the engine default. Reason: silent numeric narrowing in simulation math corrupts state in ways that are hard to trace back to a cast.
- Two static-analyzer checkers are disabled in `Chaos.Build.cs`: `cplusplus.NewDeleteLeaks` (believed to be a false positive) and `core.UndefinedBinaryOperatorResult` (false positive in the mass-property calculation). Reason: the reported defects were judged invalid; revisit if the analyzer improves.

## Performance Expectations

- The physics-thread solver tick is the module's dominant simulation hot path. New per-solve work in the inner constraint/collision loops must avoid heap allocation and virtual dispatch; use the preallocated pools and the data layouts the existing solvers rely on.
- Scene queries (`Raycast`/`Sweep`/`Overlap` on `ISpatialAcceleration`, driven through an `ISpatialVisitor`) are the second hot path, issued at high volume by gameplay on the game thread and independent of the solver tick. Per-query work in tree traversal and the visitor's per-node/per-hit callback must avoid heap allocation and virtual dispatch — the templated visitor is the customization point, not a place to add branching or allocation.
- The spatial acceleration structure those queries traverse is maintained by an asynchronous rebuild (double-buffered internal/external copies plus a pending dirty-element queue). Per-element structure-update work runs every frame and must stay on the async rebuild path; do not add work that forces a synchronous flush (`WaitOnAccelerationStructure` / `FlushAsyncAccelerationQueue`), which stalls the caller on the query structure.

## See also

- `Engine/Source/Runtime/Experimental/ChaosCore` — low-level math, geometry and spatial primitives Chaos builds on; new primitives go there.
- `Engine/Source/Runtime/PhysicsCore` — the higher-level physics interface most consumers should use instead of Chaos directly.
- `Engine/Source/Programs/HeadlessChaos` — standalone program where this module's physics correctness tests actually live.
- `Engine/Plugins/ChaosVD` — Chaos Visual Debugger; consumes the recording instrumentation compiled in via `ChaosVDRuntime`.
