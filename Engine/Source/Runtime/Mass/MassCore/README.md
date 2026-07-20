---
name: MassCore
purpose: 'Dependency-light Mass vocabulary below MassEntity: the entity handle, the element-type taxonomy (fragment/tag/chunk/shared) and its per-type bitsets, and the external-system dependency-declaration types the rest of the Mass stack builds on.'
status: production
status_remark: 'recently extracted from MassEntity; more foundational types still migrating down'
---

## Status

Carved out of `MassEntity` to give Mass a `Core`/`CoreUObject`/`TraceLog`-only base that other modules can depend on without pulling in the entity manager. The split is recent and ongoing; expect more foundational types to migrate down. The former `MassEntity` `Public/` headers are now `UE_DEPRECATED_HEADER` forwarders to the `Mass/`-prefixed headers here (e.g. `MassEntityHandle.h` -> `Mass/EntityHandle.h`); new code includes the `Mass/`-prefixed header and depends on `MassCore`, not the shim.

`FMassSystem` / `TMassSystemTraits` (in `MassSystem.h`) is the canonical way to declare an external system as a Mass dependency for thread-safety analysis. The older `TMassExternalSubsystemTraits<USubsystem>` path (`Mass/ExternalSubsystemTraits.h`) still exists and is bridged by the wrapper macros, but is marked legacy.

## Usage Notes

- This module has no runtime of its own (`FDefaultModuleImpl`). The element-type bitset registry (`UE::Mass::FElementBitSet`, its per-`EElementType` bit arrays) is populated via `FElementBitSet::OnModuleInitialized()`, which a higher-level module (`MassEntity`) drives at its startup - not on this module's load. Code that queries element bitsets before `MassEntity` has loaded sees them empty.
- Declaring a `USubsystem` as a Mass dependency: put `UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(...)` next to the subsystem's companion `FMassSystem`-derived `USTRUCT` in its header, and `UE_DEFINE_MASS_SUBSYSTEM_WRAPPER(...)` in the subsystem's `.cpp`. The `DEFINE` must live in the `.cpp`: it references the `MassCore` symbol `RegisterStaticSubsystemWrapper`, so emitting it from a header leaks a `MassCore` link dependency onto every module that merely includes the subsystem header.
- System/subsystem traits default to `GameThreadOnly = true`; a wrapper that gets this wrong silently mis-schedules Mass work across threads rather than failing loudly. Fragments must be trivially copyable unless the author opts out via `TMassFragmentTraits<T>::AuthorAcceptsItsNotTriviallyCopyable = true`.
- `FMassEntityHandle::AsNumber()` / `FromNumber()` define the canonical `uint64` packing (low 32 = `Index`, high 32 = `SerialNumber`). Serialize or network a handle as an integer only through these, never `reinterpret_cast` - the packing is the contract, not the in-memory layout.

## Testing

- No in-tree tests; these types are exercised through `MassEntityTestSuite`. The `testableEnsureMsgf` / `testableCheckf` macros (`Mass/TestableEnsures.h`) let those tests drive runtime-validation paths that would otherwise `check`-crash: inside a `UE::Mass::Test::FInProgressTestScope` they log-and-continue.

## Dependencies

Must stay limited to `Core`, `CoreUObject`, and `TraceLog`. A dependency-light base is the entire point of the split: most of the Mass stack depends on `MassCore`, so anything heavier here lands on every consumer. A dependency back on `MassEntity`, `Engine`, or any gameplay/AI Mass module would reintroduce the cycle the split removed.

## Adding new code

- Is it shared Mass vocabulary (a type, trait, or bitset) used across multiple Mass modules with no entity-manager/archetype/query logic? Yes -> here, under `Public/Mass/`. Needs the entity manager, processors, or queries -> it belongs in `MassEntity` or higher.
- Does it pull a dependency beyond `Core`/`CoreUObject`/`TraceLog`? Then it does not belong here.
- New public header -> put it under `Public/Mass/` so it is included as `#include "Mass/Foo.h"`. The two headers at the `Public/` root (`MassSystem.h`, `MassCoreTypes.h`) are the exceptions; do not add more.
- Adding a new element category? A new `FMassElement`-derived `USTRUCT` alone will not be tracked: extend `EElementType`, `FElementBitSet::DetermineElementType`, and the aggregate bitsets built in `FElementBitSet::OnTypeRegistered` together, with a `UE::Mass::IsA<>` specialization and a `DECLARE_NEWTYPEBITSET` line.
- This module has no `Internal/`; everything shared is `Public/`. If something is needed only by `MassEntity`, add it there instead.

## Deviations

- `Public/` is added to `PublicIncludePaths` so `#include "Mass/EntityHandle.h"` resolves from the include root without a module-relative path. Reason: keeps Mass headers namespaced under `Mass/` while remaining cheap to include. New public headers must live under `Public/Mass/` to participate.

## See also

- `Engine/Source/Runtime/MassEntity` - the primary consumer and source of the migration; owns the entity manager, archetypes, queries, and processors built on these types, and drives this module's `FElementBitSet` registry lifecycle.
