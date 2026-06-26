---
name: MassCommon
purpose: 'Foundational shared types for the MassGameplay plugin: quantized numeric/vector fragments, common agent fragments, index-driven deterministic randomness, processor-group name constants, and the WITH_MASSGAMEPLAY_DEBUG switch.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

The low-level leaf module of the MassGameplay plugin: the small cross-cutting types that other MassGameplay/MassAI modules share and that would otherwise have no common home. It owns no processors or subsystems.

## Usage Notes

- The quantized types (`FMassInt16Real`, `FMassInt16Real10`, `FMassInt16Vector`, `FMassSnorm8Vector`, `FMassUnorm8Real`, ...) are lossy fixed-point encodings whose precision/range is the contract (`Int16Real` = 1cm, `Int16Real10` = 10cm; the `int16` reals saturate at +/-32767; snorm/unorm assume normalized input). They exist to shrink replicated/stored fragment data, clamp on `Set`, and round-trip through `float`/`FVector`. Convert to float for arithmetic; do not use them where exact values matter.
- `UE::RandomSequence` is stateless, index-driven hashing: the same index always yields the same value. Use it to derive stable per-entity variation (speed, mesh variant) from an entity index without storing the result; offset the index to draw independent values. It is not a stateful `FRandomStream` replacement.
- `UE::Mass::Utils::IsDeterministic()` / `GenerateRandomSeed()` / `OverrideRandomSeedForTesting()` collapse to trivial inline stubs in shipping (`#if !UE_BUILD_SHIPPING`). Determinism follows `FApp::bUseFixedSeed` (set by `-FixedSeed`/`-Deterministic`); the fixed seed comes from `mass.RandomSeedOverride`. Do not rely on seed override in a shipping cook.
- `WITH_MASSGAMEPLAY_DEBUG` is defined here (`MassCommonTypes.h`) and gates debug code across the whole plugin family, not just this module; treat it as a shared switch.
- The `UE::Mass::ProcessorGroupNames` `FName` constants are the canonical execution-group anchors other modules order their processors against; their string values are effectively public API.

## Testing

No in-tree automation tests. The types are exercised indirectly through the MassGameplay/MassAI modules that consume them. A change to the rounding/clamping of the quantized types or to `RandomSequence` output is a silent behavior change for every consumer and warrants targeted coverage.

## Dependencies

- `AIModule` is a declared public dependency but is not referenced by any source in this module; it propagates to every consumer. Treat it as legacy: do not write new code here that depends on it, and removing it is a deliberate public-dependency (breaking) change.
- Despite the name this is not a Core-only utility module: it also publicly depends on `Engine` and the Mass stack (`MassCore`, `MassEntity`, `MassEngine`). Do not treat it as safe to pull into engine-free or tools code, and resist deepening its dependencies since everything in MassGameplay sits downstream of it.
- `UnrealEd` is private and `bBuildEditor`-only; keep editor-only code behind that gate.

## Adding new code

- Is the type a small, broadly-shared Mass primitive (a value type, a shared agent fragment, a group-name constant) used by two or more sibling modules? It can live here, in `Public/`. A type used by only one system belongs in that system's module.
- Is it a processor, subsystem, or anything with behavior/tick? No - this module holds no processors, subsystems, or tick-driven behavior.
- Adding a new quantized encoding? Match the existing pattern: `USTRUCT` with `Transient` integer storage plus `Set`/`Get`, and document precision and valid range in the type comment - that range is the durable contract. Clamp on overflow.
- Adding a shared processor group? Declare the `FName` `extern MASSCOMMON_API` in `UE::Mass::ProcessorGroupNames` and define it in `MassCommonTypes.cpp`; do not scatter group-name string literals at registration sites.

## See also

- `../MassNetwork` / `../MassReplication` - primary consumers of `FMassNetworkID` for networked entity identity.
