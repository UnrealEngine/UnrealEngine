---
name: MassCrowd
purpose: 'ZoneGraph-lane-based crowd simulation for Mass entities: per-lane density/branching at intersections, wait-slot arbitration at crossings, lane open/close annotation, and client/server agent representation + replication.'
status: experimental
status_remark: 'plugin is IsExperimentalVersion=true, EnabledByDefault=false (VersionName 0.4)'
---

## Purpose

Two largely independent surfaces share the module. `UMassCrowdSubsystem` owns per-ZoneGraph runtime lane state (entity tracking counts, branching density, wait-area slots, open/closed state) and is the queryable entry point for crowd navigation logic. The representation/replication surface (visualization + server-representation traits, the crowd client bubble, `FReplicatedCrowdAgent`) is a crowd-specific specialization of MassRepresentation/MassReplication and shares no state with the lane subsystem. Per-entity behavior (wandering, wait-slot claiming) lives in StateTree tasks under `Public/Tasks/`.

## Usage Notes

- An entity joins the crowd via `UMassCrowdMemberTrait` (adds `FMassCrowdTag` + a lane-tracking fragment). Visualization vs server representation are deliberately separate traits - `UMassCrowdVisualizationTrait` (clients/standalone) and `UMassCrowdServerRepresentationTrait` (dedicated server) - because the server runs representation without rendering.
- Lane runtime data exists only for lanes carrying `UMassCrowdSettings::CrowdTag`; intersection/wait-area data additionally requires `CrossingTag`. Untagged lanes are invisible to the subsystem. Tags and lane densities are project config (`UMassCrowdSettings`, `config = Plugins`), not per-actor.
- `UMassCrowdSubsystem` read accessors (`GetCrowdLaneData`, etc.) ensure on invalid/absent handles; call `HasCrowdDataForZoneGraph` first, especially during teardown. `TMassExternalSubsystemTraits<UMassCrowdSubsystem>` declares `GameThreadOnly = false, ThreadSafeWrite = false`: processors may read lane data off the game thread, but mutating calls (`SetLaneState`, `Acquire/ReleaseWaitingSlot`, `OnEntityLaneChanged`) are not safe to parallelize.
- Lane open/close is driven externally through `UZoneGraphCrowdLaneAnnotations` (a ZoneGraph annotation component), not by calling `SetLaneState` from gameplay.
- Replication rides the MassReplication client-bubble system (`AMassCrowdClientBubbleInfo`, `FReplicatedCrowdAgent`, the crowd replicator); the fast-array index is not stable across server/client, so identity travels via `FMassNetworkID`, never the array index.

## Testing

No in-tree automation tests. `MassCrowdLaneClosingTest` (`UZoneGraphCloseCrowdLaneTest`) is a `UZoneLaneTest` subclass (a `UObject` test helper attached to a ZoneGraph testing component) for manual ZoneGraph lane-state visualization, not an automation case. Behavior is validated end-to-end in crowd sample content; lane-tracking and wait-slot accounting changes need a populated ZoneGraph and a client-server run.

## Dependencies

- This module sits near the top of the Mass stack: it consumes the MassAI navigation, MassGameplay representation/LOD, and replication layers, so its public dependency surface is broad by nature. It is a consumer, not a foundation - nothing should depend on it, and the smell to avoid is a new *dependent*, not a new dependency.
- `SetupIrisSupport(Target)` is called in `MassCrowd.Build.cs`; the crowd bubble code must keep compiling under the `UE_REPLICATION_COMPILE_SERVER_CODE` / `UE_REPLICATION_COMPILE_CLIENT_CODE` splits already used in `MassCrowdBubble.h`.

## Adding new code

- Adding a new crowd capability? Prefer a StateTree task under `Tasks/` (mirroring `MassCrowdClaimWaitSlotTask`) or a processor, over widening `UMassCrowdSubsystem`. The subsystem is the lane-data store; keep per-entity behavior out of it.
- Adding per-lane runtime state? Store it on `FRegisteredCrowdLaneData` and build it in `UMassCrowdSubsystem::BuildLaneData` so it is rebuilt on ZoneGraph (re)registration, not lazily.
- Replicating a new per-agent field? Extend `FReplicatedCrowdAgent` and dirty the fast-array item; wire it through the existing crowd bubble handlers behind the server/client compile guards. Do not add a parallel bubble.
- Does it render or spawn actors? It belongs on the representation surface (`UMassCrowdRepresentationSubsystem`, the visualization/server-representation traits), which keeps the client and server paths as separate processors.

## See also

- `../../MassAI/Source/MassZoneGraphNavigation` - supplies `FMassZoneGraphLaneLocationFragment` and the lane-following primitives crowd movement builds on.
- `../../../Runtime/MassGameplay/Source/MassReplication` - the bubble/fast-array replication framework this module specializes.
- `Engine/Plugins/Runtime/ZoneGraph` - lane storage and annotation framework `UZoneGraphCrowdLaneAnnotations` plugs into.
