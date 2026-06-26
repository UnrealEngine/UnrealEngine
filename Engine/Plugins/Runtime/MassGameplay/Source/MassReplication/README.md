---
name: MassReplication
purpose: 'Server-authoritative replication of Mass entities to clients via per-client "bubble" actors carrying FastArray-serialized agent data, with LOD-driven relevance/update rate.'
status: experimental
status_remark: 'legacy AActor-bubble path in the experimental MassGameplay plugin; the Iris-based MassIrisReplication plugin is the newer alternative'
---

## Status

Replication here is the AActor-bubble implementation: each client gets one or more `AMassClientBubbleInfoBase` (`AInfo`) actors replicating `FFastArraySerializer` agent arrays over the classic `ActorChannel` model. This module does not use Iris (`MassReplication.Build.cs` does not call `SetupIrisSupport`, and `AMassClientBubbleInfoBase` derives from `AInfo`). The Iris-based successor is the separate `MassIrisReplication` plugin; new replication work should prefer it over extending this path.

## Usage Notes

- This module ships only the reusable bases; nothing replicates without per-entity-type subclasses. For each replicated type you derive `UMassReplicatorBase` (server per-entity logic), `AMassClientBubbleInfoBase` + a `TClientBubbleHandlerBase<AgentArrayItem>` (the replicated fast-array), and a `FReplicatedAgentBase` payload, wired through `UMassReplicationTrait`'s `FMassReplicationParameters` (`BubbleInfoClass`, `ReplicatorClass`).
- Server-only and client-only code is gated by `UE_REPLICATION_COMPILE_SERVER_CODE` / `UE_REPLICATION_COMPILE_CLIENT_CODE`, defined in `MassNetwork` (not here). Any net-mode-specific member must sit inside the matching guard or it breaks dedicated-server / client-only builds.
- `UMassReplicationProcessor` is server-only and subclassed per entity type; its `Execute` drives LOD then calls each replicator's `ProcessClientReplication`.
- `UMassReplicatorBase::CalculateClientReplication` and the `PostReplicated*` helpers take template callbacks rather than `TFunctionRef` deliberately (measured faster); pass lambdas/functors, do not "simplify" to type-erased callbacks.
- Grid cell size for replication relevance comes from `UMassReplicationSettings` (`config = Mass`, its sole `ReplicationGridCellSize` property); the replication LOD itself is driven by the `MassLOD` stack and per-trait parameters, not this settings object.

## Testing

No in-tree automation tests. Behavior is connection-, timing-, and LOD-shaped and is exercised only end-to-end (PIE listen-server + client, multi-client). The `DebugValidateBubbleOnServer`/`OnClient` invariant passes (gated by `UE_ALLOW_DEBUG_REPLICATION`, off by default) stand in for unit coverage. Validate any change against a real client-server session.

## Dependencies

- `MassNetwork` is load-bearing beyond types: it owns the `UE_REPLICATION_COMPILE_SERVER_CODE`/`_CLIENT_CODE` compile gates this module's headers rely on. Do not redefine those gates here.
- `UnrealEd`/`EditorFramework` are editor-only (`bBuildEditor`); keep editor-only code behind that condition.

## Adding new code

- Adding a new replicated entity type? It does not belong in this module - add the bubble/handler/replicator/agent set in the game or feature module that owns the agent, parameterized through `UMassReplicationTrait`. This module provides only the bases.
- Adding a new replicator subclass? Each distinct `UMassReplicatorBase` consumes one slot in `UMassReplicationProcessor::PerReplicatorQueries` (fixed C-array, `MAX_REPLICATOR_QUERIES = 8`). Mass requires processor-owned queries at fixed member offsets, so raise the constant rather than switching to a `TArray`.
- Adding server- or client-specific state? Gate with `UE_REPLICATION_COMPILE_SERVER_CODE` / `UE_REPLICATION_COMPILE_CLIENT_CODE`, matching the existing members; never leave net-mode-specific data ungated.
- Starting new replication work? Prefer the Iris-based `MassIrisReplication` plugin over extending this AActor path.

## Deviations

- `UMassReplicationProcessor` holds its per-replicator queries in a fixed-capacity C-array rather than a container. Reason: Mass tracks processor queries by their fixed member offset on the processor object, which a reallocating container would break.

## See also

- `../MassNetwork/README.md` - owns `FMassNetworkID`, the net-entity provider interface, and the `UE_REPLICATION_COMPILE_*` compile gates this module is built on.
- `../MassLOD/README.md` - the LOD collector/calculator that drives replication relevance and update intervals.
- `Engine/Plugins/Experimental/MassIrisReplication/Source/MassIrisReplication` - the Iris-based replication path; preferred for new work.
