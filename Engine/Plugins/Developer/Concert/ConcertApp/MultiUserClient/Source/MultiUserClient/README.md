---
name: MultiUserClient
purpose: 'Editor plugin that hosts a Multi-User `IConcertSyncClient`, the browser/session UI, and the peer-to-peer replication orchestration users interact with.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Editor-only (`UncookedOnly`). The public entry is `IMultiUserClientModule::Get()`; `GetClient()` returns the `IConcertSyncClient`, and `GetReplication()` returns the `IMultiUserReplication` interface that coordinates streams and authority.
- Public API is game-thread only. `IClientChangeOperation` submission futures, however, may complete on any thread (they resolve off the UDP messaging thread on timeout). Consumers must marshal their completion callbacks back to the game thread before touching UObjects.
- Runtime replication surface goes through `IMultiUserReplication`. Internal per-pipeline state (stream / authority / remote) is intentionally private; do not reach into `Private/Replication/` from other modules.
- Server lifecycle (launch / shutdown / connect) is exposed through the module interface. Prefer those entry points over spawning `UnrealMultiUserServer` yourself.

## Dependencies

- Private: `Concert*` sync stack, `Slate`, `PropertyEditor`, `ContentBrowser`, `SourceControl`, and — under `Target.bBuildEditor` only — `MultiUserReplicationEditor`. The editor-only sibling is loaded `PostDefault` so it can safely link against this module.
- No public dependencies. Any Blueprint / scripting-facing shape belongs in `MultiUserClientLibrary`, not here.

## Adding new code

- New user-visible replication feature? Extend `IMultiUserReplication` and implement in `Private/Replication/`. Do not widen the public surface with concrete types.
- New authoring UI (details customizations, asset actions)? `MultiUserReplicationEditor`. Runtime dockable panels (session browser, presence) stay here.
- Blueprint-callable surface? `MultiUserClientLibrary`.
- Replication object-type discovery? `Private/Replication/Stream/Discovery/` — implement a discoverer, do not hard-code type checks in the submission path.

## Deviations

- The internal three-pipeline submission model (stream, authority, remote) is documented in-code as a candidate for replacement by a server-side flow in a future engine release. Code touching submission must remain isolated behind the `IClientChangeOperation` future contract so it can be swapped without leaking into consumers.

## See also

- `../MultiUserClientLibrary/README.md` — Blueprint wrapper.
- `../MultiUserReplicationEditor/README.md` — editor UI for presets and stream authoring.
- `../../MultiUserServer/Source/MultiUserServer/README.md` — Slate UI plugin for the standalone server process.
- `../../../ConcertSync/ConcertSyncClient/README.md` — the sync client this module hosts.
