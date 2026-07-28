---
name: ConcertSyncServer
purpose: 'Server-side sync: SQLite-backed live and archived session storage, activity ledger persistence, replication authority arbitration, and file-sharing wiring.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Entry point is `IConcertSyncServer::Startup()` with a `UConcertServerConfig` and an `EConcertSyncSessionFlags` bitmask.
- Live sessions live under the configured `WorkingDir`; archived sessions under `ArchiveDir`. Both are SQLite databases; the on-disk schema is durable and must remain readable by the previous engine version's server after any change.
- `GetLiveSessionDatabase()` / `GetArchivedSessionDatabase()` return `TNonNullPtr`-wrapped handles when present. A null wrapper means the session is not open on this server — callers must check before dereferencing.
- File sharing must be configured via `SetFileSharingService()` *before* any client attempts to send a large package. The service on the server must match the one clients are configured with (both local, or both cloud) — a mismatch shows up as silent transfer failure, not a hard error.
- Session archival is fired from the server's session-closed event and is intended to be automatic. Do not open an archived session for write; the flow is restore-only.

## Testing

- Persistence, authority, and restore semantics are covered in `../../ConcertSyncTest/`. No local tests in this module.

## Dependencies

- Public: `Core`, `CoreUObject`, `Concert`, `ConcertSyncCore`, `ConcertServer`. Private: `ConcertTransport`, `Serialization`, `JsonUtilities`.
- `ShortName = "CncrtSyncSvr"` in the `.Build.cs` — required to keep Windows link paths under the OS limit; do not remove without verifying builds on Windows.
- Must not depend on `Engine`, `UnrealEd`, or any editor module. The intended host is the standalone `UnrealMultiUserServer` program.

## Adding new code

- On-disk schema change? Extend `FConcertSyncSessionDatabase` (private) and add a backward-compatible read path — the server must load databases produced by the previous version.
- Authority rule change? Implement via the existing `IReplicationWorkspace::ChangeAuthority` surface. Hard-coding admission or arbitration inside the message pump is the wrong place.
- Archival policy? Hook the server's `OnSessionClosed` and route through a session filter, do not add ad-hoc code paths that bypass the filter.

## See also

- `../../ConcertSyncCore/README.md` — wire format and ledger schema.
- `../../../ConcertMain/Source/ConcertServer/README.md` — the underlying session/participant server this layer persists.
- `../../../ConcertApp/MultiUserServer/README.md` — the standalone program that hosts an `IConcertSyncServer`.
