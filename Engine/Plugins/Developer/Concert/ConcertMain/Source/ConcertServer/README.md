---
name: ConcertServer
purpose: 'Server-side session hosting: live sessions, archived-session storage, client admission, and the event-sink contract that programs use to observe session lifecycle.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Entry point is `IConcertServerModule::Get().CreateServer(InRole, AutoArchiveFilter, EventSink)`. `FConcertServer` is private.
- The host program supplies an `IConcertServerEventSink`; the server does not persist to disk on its own. `OnLiveSessionCreated`/`OnArchivedSessionCreated`/`OnSessionDestroyed` are where hosts choose their storage layout.
- Session repositories are mounted per-process. Cross-process access to the same repository is not supported and is guarded by a `checkf` on the mount path — do not share a `WorkingDir` between two running servers.
- Admission is gated by `FOnConcertParticipantCanJoinSession`; use that hook for role-based access control instead of hacking `Session::AddClient` overrides.
- Exported sessions are removed from the live set; the files are free to move afterwards. Archive is a fast in-place variant that skips the export copy.
- Denied at runtime for the editor via `.uplugin` `ProgramDenyList`. The intended host is the standalone `UnrealMultiUserServer` or `UnrealMultiUserSlateServer`. UnrealRecoverySrv is a deprecated use of ConcertServer.

## Dependencies

- Public: `Core`, `CoreUObject`, `Concert`, `Serialization`. Private: `ConcertTransport`.
- Must not depend on `Engine` or `UnrealEd`. Server programs (`UnrealMultiUserServer`) build with `bCompileAgainstEngine=false`; any such dependency breaks the standalone build.

## Adding new code

- New client-observable server behavior? It's a protocol change: add the wire message in `Concert`, then implement here.
- New host-observable event? Extend `IConcertServerEventSink`; do not extend `IConcertServer` with a "get last event" pattern — hosts subscribe, they do not poll.
- Code that persists data to disk (session file layout, archive format)? Wrong module. `ConcertSyncServer` owns durable storage; this module keeps sessions in memory and delegates persistence through the event sink.
- Admission logic? `FOnConcertParticipantCanJoinSession` (a public delegate), not a subclass.

## See also

- `../Concert/README.md` — protocol/message definitions.
- `../ConcertClient/README.md` — sibling client.
- `../../ConcertSync/ConcertSyncServer/README.md` — higher-level server that adds SQLite-backed session/activity persistence on top of this event sink.
