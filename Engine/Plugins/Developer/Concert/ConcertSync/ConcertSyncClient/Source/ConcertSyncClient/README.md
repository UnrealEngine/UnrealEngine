---
name: ConcertSyncClient
purpose: 'Editor-side sync client: transaction and package bridges, presence actors, replication manager, and workspace coherence for multi-user editing.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Entry point is `IConcertSyncClient::Startup()` with an `EConcertSyncSessionFlags` bitmask. The flags gate transaction, package, and replication participation; do not bypass them from inside the module — callers rely on them for muted/read-only sessions.
- `GetWorkspace()` may return null before the session join completes. Do not cache the returned `IConcertClientWorkspace*`; re-query per operation.
- Sub-manager getters (`GetPresenceManager`, `GetReplicationManager`, `GetSequencerManager`) return live pointers owned by the client. Callers must not extend their lifetime; recover from a join/leave cycle by re-querying.
- Transaction bridge is invoked synchronously from `FTransactionFinalized` and uses the editor transaction system for capturing modifications to the engine. It is game-thread only and should avoid long-running tasks.
- Replication bridge tracks object visibility through world-load/data-layer/archive events and emits `OnObjectDiscovered`/`OnObjectHidden`; consumers must handle spontaneous disappearance mid-session (e.g., data layer unload), not just at join/leave.
- VR presence is implemented as a subclass of the standard presence actor. Add controller/hand representation there rather than branching in the manager.
- The transaction bridge has many consumers as a way to hook into the transaction system and provide a cross platform mechanism to support synchronization of editor state.  Any modification to this class should consider different consumers beyond just the use case within Multi-user.
- The package manager heavily leverages the Hot Reload system in the editor. Much of the package management code is shared with the SandboxedEditing plugin. Rather than copying this code, refactor the uses here and in SandboxedEditing so that a common framework is used.
- Avoid adding classes to the base class filter. These carry downstream and can incur a cost on other consumers of the transaction bridge.

## Testing

- Coverage lives in `../../ConcertSyncTest/` (replication client manager, bridge behavior, presence). No local tests in this module.

## Dependencies

- Public: `Core`, `CoreUObject`, `Engine`, `Concert`, `ConcertClient`, `ConcertSyncCore`.
- Private: heavy — includes `UnrealEd`, `LevelEditor`, `Sequencer`, `SourceControl`, `AssetRegistry`, `Slate`. `DirectoryWatcher` is dynamically loaded rather than a hard link.
- This module is editor-only by construction. The editor-heavy private deps are the intended shape; do not attempt to make it consumable by cooked targets. If you need a runtime replication client, that is a different module (not this one).

## Adding new code

- New replication behavior on the client? Extend or implement `IConcertClientReplicationBridge`. Hard-coded class checks inside the manager are the wrong place.
- New presence variant (VR, mobile, spectator)? Subclass `AConcertClientPresenceActor` and register through the presence manager — do not fork the manager.
- New editor UI surface? Belongs in `MultiUserClient` or `ConcertClientSharedSlate`; this module owns state, not UI.
- Need to modify or improve transaction handling? See `FConcertClientTransactionBridge`. Avoid changing the ordering of transaction processing; it has been hardened over time and the issue is not likely there. Use delegates to hook into the transaction bridge rather than modifying it. Applying transactions has downstream effects and should follow the rule that a receiving client can apply the transaction and end up in the same state as the sending client.
- Bug reported in Multi-user? First validate that there is not a general undo/redo bug. If there is a bug with undo/redo then that bug will carry forward with Multi-user.

## See also

- `../../ConcertSyncCore/README.md` — wire format and activity types.
- `../../ConcertSyncServer/README.md` — the remote authority.
- `../../../ConcertApp/MultiUserClient/README.md` — the editor plugin that hosts an `IConcertSyncClient` and drives the UI.
