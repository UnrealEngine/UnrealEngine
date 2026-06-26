---
name: MassCore
purpose: 'Foundational Mass vocabulary below MassEntity: the element-type taxonomy (fragments/tags/shared/chunk), the entity handle, type-bitset machinery, and the cross-thread/trait declarations the rest of Mass builds on.'
status: production
status_remark: 'recently extracted from MassEntity'
---

## Status

Carved out of `MassEntity` to give Mass a `Core`/`CoreUObject`-only base that other modules can depend on without pulling in the entity manager. The split is recent; expect more foundational types to migrate down from `MassEntity`. The corresponding `Public/` headers in `MassEntity` are deprecated forwarders to the `Mass/`-prefixed headers here.

## Usage Notes

- This module has no runtime of its own (`FDefaultModuleImpl`). The `FElementBitSet` type registry is initialized and torn down by `MassEntity`'s module startup (`UE::Mass::FElementBitSet::OnModuleInitialized()`), not on this module's load. Code that uses `FElementBitSet`/per-type bit arrays before `MassEntity` has loaded sees them empty.
- `FMassEntityHandle::AsNumber()` / `FromNumber()` define the canonical `uint64` packing (low 32 = `Index`, high 32 = `SerialNumber`). Code that serializes or networks a handle as an integer must round-trip through these, not `reinterpret_cast`.
- Subsystems, shared fragments, and non-trivially-copyable fragments opt in by specializing `TMassExternalSubsystemTraits` / `TMassSharedFragmentTraits` / `TMassFragmentTraits`. A subsystem with no specialization defaults to `GameThreadOnly = true`; getting this wrong silently mis-schedules Mass work.

## Testing

No in-tree tests. These types are exercised through `MassEntityTestSuite`.

## Dependencies

Must stay limited to `Core`, `CoreUObject`, and `TraceLog`. A dependency-light base is the entire point: `MassEntity` and most of the Mass stack depend on MassCore, so a heavier dependency here lands on every consumer. A dependency back on `MassEntity`, `Engine`, or any gameplay/AI Mass module would reintroduce the cycle the split removed.

## Adding new code

- Is it a shared *type* or trait used across multiple Mass modules with no entity-manager/archetype/query logic? Yes -> here, under `Public/Mass/`. Needs the entity manager, processors, or queries -> it belongs in `MassEntity` or higher.
- Does it pull a dependency beyond `Core`/`CoreUObject`/`TraceLog`? Then it does not belong here.
- Adding a new element category? It needs a base `USTRUCT` under `FMassElement`, a matching `EElementType` entry, a `UE::Mass::IsA<>` specialization, and a `DECLARE_NEWTYPEBITSET` line.
- This module has no `Internal/`; everything shared is `Public/`. If something is needed only by `MassEntity`, prefer adding it there.

## Deviations

- `Public/` is added to `PublicIncludePaths` so `#include "Mass/EntityHandle.h"` resolves from the include root without a module-relative path. Reason: keeps Mass headers namespaced under `Mass/` while remaining cheap to include. New public headers must live under `Public/Mass/` to participate.

## See also

- `Engine/Source/Runtime/MassEntity` - the primary consumer; owns the entity manager, archetypes, queries, and processors built on these types, and drives this module's bitset registry lifecycle.
