---
name: 'ChaosCore'
purpose: 'Foundational math primitives, precision-agnostic type aliases, and per-index attribute containers shared by every Chaos physics module'
status: 'production'
---

## Status

`production`, despite the `Experimental/ChaosCore` path — the whole Chaos stack lives under `Experimental/` for historical reasons. This module ships as the base of the default physics engine; treat its public surface as stable.

## Usage Notes

- `FReal` is `double` (`Real.h`). Code that should track the engine's global precision must use the `FReal`-based aliases in `Core.h` (`FVec3`, `FRotation3`, `FRigidTransform3`, …); reach for the explicit `FRealSingle`/`FVec3f` variants only where a specific precision is deliberately required, never as a default. `bRealTypeCompatibleWithISPC` exists so ISPC-backed code can branch on the active precision without inspecting the type.
- `ChaosVersionGUID` (`Core.h`) is the DDC/serialization version key for all Chaos data. Any change to how Chaos serializes must bump it to a freshly generated GUID — on a merge conflict, generate a new one rather than accepting either side, or stale DDC/cooked data will load and crash.

## Testing

The main unit test suite for all physics modules is present in the HeadlessChaos or ChaosPhysicsTests targets.

## Adding new code

- New math/geometry primitive or type alias? It goes in `Public/Chaos/` alongside `Vector.h`/`Matrix.h`/`Core.h`.
- Need both a `double` and a `float` form? Template on the scalar type and expose `FReal`/`FRealSingle` aliases (as `TVector` does), rather than duplicating the implementation per precision.
- Adding per-index / per-particle attribute storage? Register a `TArrayCollectionArray` on a `TArrayCollection` — the canonical pattern for keeping parallel attribute arrays resized in lock-step — instead of hand-managed parallel `TArray`s.
- Does the code need `UObject`/reflection, or anything above `Core`? Then it does not belong here; put it in the main Chaos module or higher.

## Deviations

- `UnsafeTypeCastWarningLevel = Error` in `ChaosCore.Build.cs`, stricter than the engine default. Reason: narrowing casts in precision-sensitive math silently corrupt simulation values.
- `CHAOS_CHECK` / `CHAOS_ENSURE` / `CHAOS_LOGF` (`ChaosCheck.h`) wrap `check`/`ensure`/`UE_LOGF` behind `CHAOS_CHECKED` (target `bUseChaosChecked`, off by default) instead of calling them directly. Reason: physics assertions must be toggleable independently of the engine's global `DO_CHECK` and strippable from hot simulation code; the non-checked forms still evaluate their condition, so side effects are preserved.

## Performance Expectations

Types here sit on the physics simulation hot path — per-tick, frequently under `ParallelFor`. New primitives and container operations must avoid heap allocation and incidental copies; that constraint is why `TObjectPool` and the explicit int8 SIMD vector types exist rather than plain containers.

## See also

- `Engine/Source/Runtime/Experimental/Chaos` — the main Chaos module; primary consumer and the reference for how these primitives and containers are actually used.
- `Engine/Source/Runtime/PhysicsCore` — higher-level physics module; game and engine code should generally depend on this (or `Engine`) rather than on ChaosCore directly.
