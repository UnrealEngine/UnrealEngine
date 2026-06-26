---
name: MassNetwork
purpose: 'Net-mode-agnostic identity layer for Mass replication: maps FMassNetworkID <-> FMassEntityHandle through a provider registry, and stamps fresh NetIDs onto entities server-side.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

This module owns the *identity* half of Mass replication, split from any concrete transport. Three pieces, all keyed on `FMassNetworkID` (the type itself lives in `MassCommon`, a `FSequentialIDBase`, not here):

- `FMassNetworkIDFragment` - the per-entity NetID slot.
- `UMassNetworkSubsystem` - a provider registry and event hub for NetID -> `FMassEntityHandle` resolution.
- `UMassNetworkIDFragmentInitializer` - a server/standalone observer that assigns NetIDs as entities gain the fragment.

## Usage Notes

- Resolution is indirected on purpose: concrete `IMassNetEntityProvider` implementations (the replication transports) `RegisterProvider` themselves; consumers call `UMassNetworkSubsystem::FindEntityByNetID` and subscribe to `OnEntityBound`/`OnEntityUnbound`, never depending on a concrete provider. Do not reach past the subsystem to a transport.
- Lookup is first-hit-wins in registration order; the design invariant is that at most one provider holds a binding for a given NetID at a time. Staleness gating (re-resolving a removed-then-re-added NetID) is each provider's concern - providers call `NotifyEntityBound`/`NotifyEntityUnbound` only after their own gate accepts, and the subsystem just rebroadcasts.
- NetID authority is net-mode-split: on server/standalone `UMassNetworkIDFragmentInitializer` (a Mass observer on `FMassNetworkIDFragment` add) stamps a fresh ID via `GetNextAvailableMassNetID`; on clients the ID arrives from the wire and is written by the receiving replication path. The fragment is never the source of truth on a client.
- `GetNextAvailableMassNetID` is single-threaded (game-thread observer only) and backed by a process-global static counter (not per-world, despite living on a `UWorldSubsystem`); it is guarded by an MT access detector that trips if called off the game thread.
- The subsystem exists only on game worlds (`ShouldCreateSubsystem` gates on `IsGameWorld`).

## Testing

No in-tree automation tests. The bind/resolve flow is exercised end-to-end by the replication transports that consume this module (`MassReplication`, the MassIris* plugins) under client-server play; validate changes to the provider registry or net-mode gating under an actual dedicated-server + client session.

## Dependencies

- Public dependencies are deliberately minimal (`Core`, `CoreUObject`, `Engine`, `MassCore`, `MassEntity`, `MassCommon`). The module must not depend on any replication module - the dependency arrow points the other way, and inverting it would defeat the provider indirection and create a cycle.

## Adding new code

- Adding a new way to resolve NetID -> entity? Implement `IMassNetEntityProvider` in the owning transport's subsystem and `RegisterProvider` it; do not extend `UMassNetworkSubsystem` with provider-specific logic.
- Adding NetID assignment for a new net mode? Adjust the execution-flags/net-mode gate on `UMassNetworkIDFragmentInitializer` (currently Standalone + Server); do not add a second initializer that races the counter.
- Adding bind/unbind reactions? Subscribe to the subsystem delegates from the consuming module; do not add consumer-specific notifications here.
- Server-only or client-only code? Gate with `WITH_SERVER_CODE` / the `UE_REPLICATION_COMPILE_*` macros (in `MassNetworkTypes.h`) rather than re-deriving the conditions inline. Code needing a concrete replication transport is in the wrong module.

## See also

- `../MassCommon/README.md` - defines `FMassNetworkID` (a `FSequentialIDBase`), the key this whole module operates on.
- `../MassReplication/README.md` - a primary `IMassNetEntityProvider` consumer; supplies a provider and drives binds/unbinds.
- `Engine/Plugins/Experimental/MassIrisReplication/Source/MassIrisReplication` - Iris-based transport; another provider that resolves NetIDs through this registry.
