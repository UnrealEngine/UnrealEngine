---
name: Concert
purpose: 'Session-protocol layer: message struct definitions, participant metadata, version handshake, and the file-sharing service contract shared by every Concert client and server.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Everything here is transport-neutral and endpoint-neutral. Client- and server-only surface belongs in `ConcertClient` / `ConcertServer`.
- Wire-format types (`FConcertMessageData` and everything in `ConcertMessages.h`) are protocol contracts. Changing one requires rebuilding both server and client: there is no wire compatibility across message type changes, so changing a data type breaks existing wire communication. This is generally OK because client and server builds are required to match build CLs.
- `IConcertFileSharingService` is a separate channel for large payloads. Message transport must not grow to carry file-sized blobs; add to the file-sharing surface instead.
- Shared pointer types across this module are `ESPMode::ThreadSafe`. Callers may hold references across threads; do not add non-thread-safe variants.
- ConcertVersion is used to check version compatibility between stored sessions. Session compatibility depends on the engine version and CL number. This prevents users from joining sessions that are not compatible with their engine version.
- ConcertLogger is an enhanced logger designed to capture every message sent through Concert. It is not enabled by default but can be enabled at runtime. Multiple loggers can exist for each client connection. Loggers are CSV formatted and will generate a lot of data.

## Dependencies

- Public: `Core`, `CoreUObject`, `Serialization`, `ConcertTransport`. The `CoreUObject` dependency is necessary (message structs are `USTRUCT`s serialized by reflection); a comment in `Concert.Build.cs` flags long-term removal as aspirational, not planned.
- Must not depend on `Engine`, `UnrealEd`, or any renderer/audio module. The plugin ships as `UncookedOnly` and is loaded by standalone tools (`UnrealMultiUserServer`) where those modules are absent.

## Adding new code

- New wire message? Add the `USTRUCT` under `Public/ConcertMessages.h` (or a sibling).
- Participant / session metadata field? Extend `FConcertSessionClientInfo` / `FConcertClientInfoUpdate`.
- Server-side or client-side only behavior? Wrong module — this one defines the shared protocol; put it in `ConcertServer` or `ConcertClient`.
- File-transfer feature? Extend `IConcertFileSharingService` rather than adding blob fields to messages.

## See also

- `../ConcertTransport/README.md` — endpoint layer, identifier tables, scratchpad; everything here is layered on top of it.
- `../ConcertClient/README.md`, `../ConcertServer/README.md` — the client and server implementations that speak this protocol.
