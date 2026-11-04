---
name: 'AutoRTFM'
purpose: 'Runtime library for AutoRTFM software transactional memory.'
status: 'production'
---

## Purpose

AutoRTFM makes ordinary C++ transactional, so that side effects can be rolled back on failure as if they never happened. This module has two public surfaces.
Consumers use the C++ API in `Public/AutoRTFM/` (`Transact`, `Open`, the `OnCommit` / `OnAbort` callback family, hazard reporting).
The EpicClang compiler is the other consumer, emitting calls to the C runtime entry points this module implements (`autortfm_record_write`, function lookup, and so on).
The conceptual model of open versus closed code, committing, aborting and hazards is covered in [Documentation/README.md](Documentation/README.md).

## Usage Notes

- Wrap work in `AutoRTFM::Transact` to run it transactionally, so that if it aborts every heap write is rolled back as though it never ran. Most single-threaded logic needs no other changes. `AutoRTFM::Open` escapes to uninstrumented execution, and `OnCommit` / `OnAbort` defer work to the transaction's outcome.
- Not everything can be rolled back. Threading and shared-resource operations such as atomics and locks, and non-trivial object ownership crossing the open/closed boundary, are hazards that need manual handling. These are covered in [Documentation/README.md](Documentation/README.md) and [Documentation/CrossBoundaryOwnershipHazards.md](Documentation/CrossBoundaryOwnershipHazards.md).
- Control which functions get an instrumented (closed) variant with the `AUTORTFM_*` mode attributes, documented in [Documentation/ModesAndAttributes.md](Documentation/ModesAndAttributes.md).
- Make un-instrumentable code such as prebuilt binaries, ISPC, and third-party libraries callable from closed code with `.aem` external mapping files, described in [Documentation/ExternalMappings.md](Documentation/ExternalMappings.md), rather than source attributes.
- The public headers compile with or without the AutoRTFM compiler, and without it `Transact` runs its closure directly with no rollback. Branch on `UE_AUTORTFM_ENABLED` (see [Public/AutoRTFM/Defines.h](Public/AutoRTFM/Defines.h)) for code that must differ. Engine process setup calls `AutoRTFM::InitializeForUE` from Core's [AutoRTFMUE.h](../Core/Public/AutoRTFM/AutoRTFMUE.h).

## Testing

- [AutoRTFMTests](../../Programs/AutoRTFMTests) is the standalone Catch2 test suite for the runtime, and [AutoRTFMEngineTests](../../../Restricted/NotForLicensees/Source/Programs/AutoRTFMEngineTests) exercises AutoRTFM against a full engine. Both must be built with the AutoRTFM compiler.
- `AutoRTFMTests` ships several `*.Target.cs` variants (exceptions, ICU, STATS, modular, merge-modules) to validate the runtime across link and allocator configurations. A change affecting one of those configurations must be validated against the matching target.
- Compiler instrumentation behavior is covered by FileCheck lit tests in [EpicClang/Lit/AutoRTFM](../../Programs/EpicClang/Lit/AutoRTFM).
- [Public/AutoRTFM/Testing.h](Public/AutoRTFM/Testing.h) is a consumer-facing helper for writing transactional tests.

## Dependencies

Header-only dependency on Core (`PrivateIncludePathModuleNames`), used solely for the DLL export macros in `HAL/Platform.h`.
This must not become a link dependency, because Core depends privately on AutoRTFM and a real dependency would be circular.
Nothing here may use `FString`, logging, `UObject`, or config; that belongs in Core's UE layer.

## Adding new code

- Will it compile and behave correctly when the target is built without the AutoRTFM compiler? It must. Branch on `UE_AUTORTFM_ENABLED` rather than assuming instrumentation is present.
- Does it need Core or `UObject` types, logging, or cvars? Then it belongs in Core's `AutoRTFM/AutoRTFMUE.*`, not here.
- Adding a runtime entry point the compiler emits calls to? Give it an `autortfm_` name on the `extern "C"` surface, implemented in [Private/CompilerInterface.cpp](Private/CompilerInterface.cpp). It usually needs an `internal`-mode mapping so closed code calls it directly.
- Mapping stdlib or third-party symbols? Add or edit a `.aem` file in `Public/` and wire it in `AutoRTFM.Build.cs`. Editing one rebuilds every dependent module.

## Deviations

- `SUPPRESS_PER_MODULE_INLINE_FILE` in `AutoRTFM.Build.cs`. Reason: the runtime does not use Core's standard `operator new` / `delete` overloads.
- A large warnings-as-errors set well beyond the engine baseline (shadowing, unsafe casts, 64-to-32 narrowing, and more). Reason: this is new code with no dependencies on other engine modules, so it opts into every warning it reasonably can to catch bugs early.

## Performance Expectations

The closed-code write barrier (`autortfm_record_write*`) runs on heap stores inside a transaction, and the abort path walks the resulting undo log to reverse them, so both are hot.
These paths do allocate, but should touch the engine heap infrequently.
The module's bump and pool allocators (`BlockAllocator.h`, `Pool.h`) sub-allocate from large blocks, spilling to the heap only when a block is exhausted; code on these paths should preserve that.

## See also

- [Documentation/README.md](Documentation/README.md) — user guide covering open versus closed code, committing, aborting, hazards, and dpcvars.
- [Documentation/ModesAndAttributes.md](Documentation/ModesAndAttributes.md) — AutoRTFM modes and attribute reference.
- [Documentation/ExternalMappings.md](Documentation/ExternalMappings.md) — `.aem` external mapping file format.
- [Documentation/CrossBoundaryOwnershipHazards.md](Documentation/CrossBoundaryOwnershipHazards.md) — cross-boundary ownership hazard taxonomy.
- [Documentation/Coverage.md](Documentation/Coverage.md) — closed-function coverage runtime and coverage file format.
- [../../Programs/EpicClang/Docs/AutoRTFM.md](../../Programs/EpicClang/Docs/AutoRTFM.md) — the compiler instrumentation design that emits calls into this runtime.
- [../Core/Public/AutoRTFM/AutoRTFMUE.h](../Core/Public/AutoRTFM/AutoRTFMUE.h) — UE integration layer (initialization, logging, custom rollback).
