---
name: MassIrisRepresentationReplication
purpose: 'Actor-binding companion to MassIrisReplication: traits, processors, and proxy-extension subscribers that bind Iris-replicated Mass entities to UE actors via MassRepresentation/MassActors.'
status: experimental
status_remark: 'plugin is IsExperimentalVersion=true, EnabledByDefault=false'
---

## Purpose

The `MassIrisReplication` core plugin replicates entity fragments only and has no dependency on MassRepresentation, MassActors, or MassReplication. This module is the opt-in layer that adds actor-entity binding on top: it spawns/suppresses representation actors per net role, enables Iris replication on Mass-spawned actors, and routes server-assigned NetIDs to `UMassAgentComponent` so replicated actors drive their entities. Use the core plugin alone for ISM-only entities that never need an actor.

## Status

Experimental and disabled by default. The actor-management split (this module vs the actor-agnostic core) is the intended end state; the example serializer and its settings are scaffolding for demonstrating the core's fragment-serializer extension point, not a production feature.

## Usage Notes

- Entry point is the `UMassNetActorReplicationTrait` drop-in trait. It does NOT mutate `FMassRepresentationParameters`; it validates (via `ValidateTemplate`) that a visualization trait placed BEFORE it in the config supplies a MassIrisReplication-aware setup (the `RepresentationActorManagementClass`, per-role `LODRepresentation`, and `bForceActorRepresentationForExternalActors` contract is documented in full on the trait header). Misconfiguration fails the editor validate pass, not silently at PIE.
- Per-role LOD divergence requires separate entity configs per role: `FMassRepresentationParameters` is a single const shared fragment, so one config cannot satisfy both server (HighResActor) and client (ISM baseline) layouts.
- The example transform serializer (`Private/MassNetExampleTransformSerializer.*`) is demonstration scaffolding, OFF by default, toggled by `bRegisterExampleTransformSerializer` under Project Settings > Mass. It registers process-wide by fragment type (every `FTransformFragment`-bearing replicated entity, no per-config scoping) and is part of the wire contract: the opt-in must match on server and client or the SchemaId mismatch hard-rejects the connection.
- Module subscribers bind per-world (keyed by `FObjectKey(World)`) and unbind in both world teardown and `ShutdownModule`; a broadcast into this module after unload is an access violation, so the per-world handle map and its teardown are load-bearing.

## Testing

No in-tree automation tests. The binding flow is net-mode- and timing-shaped (listen-server, dedicated-server, and pure-client worlds bind different subsystem sides) and is validated end-to-end against a client-server run, not unit tests. Any change to the proxy-subscription lifecycle, the client/server role gating, or the example serializer's bit layout must be exercised under all three net modes.

## Dependencies

- Deliberately does NOT depend on `MassReplication` (the legacy system). Actor-binding writes route through `UMassNetClientSubsystem` -> `UMassNetworkSubsystem` (the neutral coordinator); `UMassAgentSubsystem` subscribes regardless of which provider fired the bind. Include `MassNetworkFragments.h` for `FMassNetworkIDFragment` rather than reaching into a `MassReplication` header.
- `MassIrisReplication` (the core) must load before this module's world delegates bind; the module forces this with `LoadModuleChecked` in `StartupModule`. New code that subscribes to core subsystem delegates must preserve that ordering.

## Adding new code

- Does it need actor/representation binding (spawn suppression, NetID-to-actor pairing, replicated-actor LOD)? Yes -> here. Fragment replication only (no actors, no `UMassAgentComponent`, no MassRepresentation/MassActors) -> the core `MassIrisReplication` plugin, which must stay free of that footprint.
- Adding a client/server behavioral split on a representation actor? Subclass `UMassNetRepresentationActorManagement` and gate on authority / net mode, matching the existing `GetOrSpawnActor`/`SetActorEnabled`/`TeleportActor` overrides; do not add client-suppression logic elsewhere.
- Adding a client-side processor that writes `FTransformFragment`? It must pin `bRequiresGameThreadExecution = true`: the core client apply path writes those transforms via a queryless memcpy the dependency solver cannot see, so off-GT scheduling is an unsolvable data race.
- Adding a config knob? If it is a real wire contract it belongs in the core plugin's settings, not in this module's settings class, which is intentionally limited to example/demo opt-ins.
- Public vs private: types referenced by entity configs or designer-facing traits/processors go in `Public/`; example/demo code and the settings object stay in `Private/`. There is no `Internal/` surface.

## See also

- `../MassIrisReplication` - the actor-agnostic core this module extends; owns the fragment replication, the proxy/subsystem delegates subscribed here, and the `FMassNetFragmentSerializerRegistry` the example serializer registers into.
