---
name: MassIrisReplication
purpose: 'Iris-native network replication of Mass entities: an auto-generated, reflection-driven replication schema per archetype, transported through a proxy-per-entity Iris object.'
status: experimental
status_remark: 'plugin is IsExperimentalVersion=true, EnabledByDefault=false; the Iris-based successor to the legacy MassReplication client-bubble system'
---

## Status

The ECS-native replacement for the legacy `MassReplication` client-bubble path. Only `EMassNetReplicationMode::ProxyPerEntity` is implemented: one `UMassNetGenericProxy` UObject and one Iris net ref handle per replicated entity. This is O(N) UObjects in replicated-entity count and is the known scalability ceiling for large crowds; the planned `SpatialCell` mode that amortizes to O(N/K) per cell is designed (see the SCALABILITY block in `MassNetProxy.h`) but not built. Do not assume cell-based replication exists. Despite being the replacement, this module still force-loads legacy `MassReplication` at startup (see Dependencies).

## Usage Notes

- Opt an entity in by adding `UMassNetReplicationTrait` to its `MassEntityConfigAsset`. The replicated schema is derived at runtime from the archetype's fragment `UPROPERTY` reflection; there is no hand-authored descriptor or data asset. Iris must be enabled on the net driver (`bUseIris=true`).
- Replication policy mirrors UE struct-rep convention: POD `UPROPERTY` fields replicate by default; `UPROPERTY(NotReplicated)` excludes one. Non-POD fields (`TArray`, `FString`, `TObjectPtr`, ...) cannot ride the memcpy fast path and are silently dropped with a Warning - route them through `IMassNetFragmentSerializer` (custom pack/unpack, optional quantization, a `GetVersionTag` folded into the SchemaId).
- Project-level `UMassIrisReplicationSettings` (Project Settings > Mass) carries the whole-fragment exclusion, per-property exclusion, and ReplicateOnce lists - the only way to special-case engine fragments a project does not own (e.g. `FTransformFragment`). These lists are part of the wire contract: they change the auto-built schema and therefore the SchemaId, so server and client MUST share identical values - a mismatch is a hard connection reject (SchemaId mismatch), never silent corruption.
- Downstream gameplay modules that run server-authoritative simulation locally on the client (movement, AI) should register their driving tags with `FMassNetSimulationTagRegistry` from `StartupModule`; the factory strips those tags from client-spawned entities so local processors do not overwrite replicated state. The core module registers `FMassCodeDrivenMovementTag` this way.
- Hot-reload / live coding of a Mass fragment struct dangles the cached `FProperty*` held by built profiles; treat fragment-struct hot-reload as requiring a server/client restart.

## Testing

Automation tests live in the sibling `MassIrisReplicationTestSuite` (UncookedOnly) under `System.Mass.IrisReplication.*`, on the `AITestSuite`/`MassEntityTestSuite` harness. Coverage is the offline, game-thread schema machinery only: `FMassNetProfileBuilder` (fragment scan, POD vs custom-serializer classification, slot layout, SchemaId determinism) and exclusion/ReplicateOnce parsing. The end-to-end server/client path (Iris transport, proxy lifecycle, client apply) is not unit-tested here; validate it with a live client-server run.

## Dependencies

- `IrisCore` is a public dependency and the module's public surface exposes Iris types directly (e.g. `UE::Net::FNetRefHandle` on the net fragment, the `UNetObjectFactory`-derived factory, the prioritizer configs). A consumer therefore transitively pulls Iris; this module cannot be made Iris-agnostic. (`MassNetServerSubsystem.h` re-typedefs `UE::Net::FNetObjectFactoryId` locally only to avoid including the Iris factory-registry header in that one place.)
- `MassLOD`, `MassMovement`, `MassSpawner`, `MassSimulation` are private (referenced only from `Private/*.cpp`); keep new such usage private so consumers do not transitively pull them.
- The module force-loads legacy `MassReplication` in `StartupModule` via `LoadModuleChecked`. This is load-bearing, not vestigial: Iris factory IDs are assigned sequentially and must match between `-server` and `-game`, so the bubble net-object factory must register before this module's. Do not remove it even though the bubble system is otherwise legacy.
- Editor-only code (Details dropdowns, `GetOptions` providers) belongs in the sibling `MassIrisReplicationEditor` module, not behind `WITH_EDITOR` here.

## Adding new code

- Replicating a non-POD or quantized fragment? Implement `IMassNetFragmentSerializer` and register it with `FMassNetFragmentSerializerRegistry` at module startup - do not extend the memcpy fast path to special-case a type.
- Changing anything that alters the wire layout (creation header, the per-frame slot, a serializer's bytes)? Bump the matching version gate so a mismatched peer is rejected cleanly: `MassNetProtocolVersion` for the header, a serializer's `GetVersionTag` for its slot. The SchemaId already covers fragment-layout drift automatically.
- Adding a member to a const-shared fragment here (e.g. the schema fragment)? It MUST be `UPROPERTY()` - the const-shared dedup only serializes reflected members, so a non-reflected member collapses distinct traits onto one cached instance.
- Caching anything keyed on the simulation-tag set? Gate on `FMassNetSimulationTagRegistry::GetGeneration()`, not `GetTags().Num()` - an unregister+register pair leaves the count unchanged but changes the set.
- Public vs private: a header belongs in `Public/` only if a consuming module or the editor module needs it (the trait, subsystems, settings, registries, the serializer interface, the proxy/factory types). There is no `Internal/`.

## Deviations

- `static_assert(PLATFORM_LITTLE_ENDIAN == 1)` in `MassIrisReplicationModule.cpp` hard-fails the build on big-endian. Reason: the POD fast path memcpys native-endian fragment bytes into the replicated buffer; cross-endian transport would silently corrupt them, so the module is locked to the (universally little-endian) shipping platforms. Mixed-endian deployments must route every fragment through a custom serializer.

## See also

- `Engine/Plugins/Runtime/MassGameplay/Source/MassReplication` - the legacy client-bubble system this module supersedes; still force-loaded for factory-ID ordering, otherwise historical, not a reference implementation.
- `../MassIrisReplicationEditor` - sibling editor module supplying the prioritizer-profile dropdown for the runtime config types.
- `../MassIrisReplicationTestSuite` - sibling test module (schema-layer automation tests).
