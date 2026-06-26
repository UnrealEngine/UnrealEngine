---
name: MassAIReplication
purpose: 'Client-bubble and processor handlers that replicate ZoneGraph path-following state (lane location, move target, short-path request) for Mass crowd agents.'
status: experimental
status_remark: 'built on the legacy MassReplication client-bubble system; consumed by MassCrowd'
---

## Status

This module extends the legacy `MassReplication` client-bubble (FastArray) replication path, whose Iris-based successor is the separate `MassIrisReplication` plugin. The path-following handlers here are stable and used by MassCrowd, but are downstream of that migration; do not adopt them as a template for new replicated Mass state without checking the Iris direction.

## Usage Notes

- This module ships no processors/fragments/subsystems of its own. It provides three building blocks a consumer composes into its own bubble/agent/replicator types: `FReplicatedAgentPathData` (the wire payload), `TMassClientBubblePathHandler<AgentArrayItem>` (bubble-side), and `FMassReplicationProcessorPathHandler` (server-side). `MassCrowd` (`MassCrowdBubble`, `MassCrowdReplicatedAgent`, `MassCrowdReplicator`) is the reference consumer.
- A consumer's `FReplicatedAgentBase`-derived agent must embed an `FReplicatedAgentPathData` member and expose `FReplicatedAgentPathData& GetReplicatedPathDataMutable()`; `TMassClientBubblePathHandler::SetBubblePathData` calls that accessor by name - a compile-time contract, not a virtual.
- Server-only and client-only members are gated by `UE_REPLICATION_COMPILE_SERVER_CODE` / `UE_REPLICATION_COMPILE_CLIENT_CODE` (defined in `MassNetwork`, reached transitively through `MassReplication`); code here must respect the same gating or it fails to compile on server- or client-stripped targets.
- Replication is delta-keyed on `FMassMoveTargetFragment` action ID: the server marks an item dirty only when the move-target action changes, and the client re-derives the short path locally via `UE::MassNavigation::ActivateAction*` rather than replicating the path. Client apply requires `UZoneGraphSubsystem` and `UMassSimulationSubsystem` (null-checked; the apply is skipped with a visual-log error if absent).

## Testing

No in-tree tests. Coverage is end-to-end through MassCrowd under client-server play; validate replication changes there, on both server and client targets.

## Dependencies

- Hard-depends on `MassReplication` (the bubble framework), `MassZoneGraphNavigation`/`ZoneGraph` (the path representation being replicated), and `MassNavigation` (which owns `FMassMoveTargetFragment`). The replicated state is ZoneGraph lane coordinates; a consumer not using ZoneGraph navigation cannot use this module.
- `EditorFramework`/`UnrealEd` are private and `bBuildEditor`-only; there is no editor-only code in the module (boilerplate from the module template).

## Adding new code

- Adding a replicated field? It belongs on `FReplicatedAgentPathData` only if it is ZoneGraph path-following state, and must be mirrored through all stages (pack in the fragment-taking constructor, unpack in init and apply). Non-path agent state belongs in a sibling handler in the consuming module, as MassCrowd does for position/yaw.
- Is it a generic Mass replication primitive? It belongs in `MassReplication`, not here.
- New template handler code stays header-only under `Public/` so consumers instantiate it against their own `AgentArrayItem`; only non-templated bodies go in `Private/`.

## See also

- `Engine/Plugins/AI/MassCrowd/Source/MassCrowd` - reference consumer; wires these handlers into a concrete replicated agent and bubble.
- `Engine/Plugins/Runtime/MassGameplay/Source/MassReplication` - the underlying client-bubble framework this module extends.
- `../MassZoneGraphNavigation` - owns the lane/move-target fragments and the `ActivateAction*` helpers used to rebuild paths client-side.
