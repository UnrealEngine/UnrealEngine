---
name: ConcertTransport
purpose: 'Lowest-level endpoint messaging for Concert: reliable/unreliable send, portable `FName` serialization via identifier tables, per-endpoint scratchpad, and protocol tracing.'
status: production
---

## Usage Notes

- Endpoints are created through `IConcertTransportModule::Get().CreateEndpointProvider()`; there is no supported way to construct an `IConcertLocalEndpoint` directly.
- `FName` fields inside Concert messages are round-tripped via `FConcertIdentifierWriter` / `FConcertIdentifierRewriter` — those keep serialized size stable so tagged-property (per-field) archives survive re-writing. Never pass raw `FName::GetDisplayIndex()` across the wire; it is not portable across processes or engine versions.
- Comparison inside the identifier table is case-sensitive on display strings. Introducing a case-insensitive lookup would break peers running on case-sensitive filesystems.
- Message handlers run on the endpoint's tick thread. Blocking in a handler stalls all inbound processing for that endpoint and can cause client connections to drop; move expensive work off the handler. Once a connection is established it should continue to persist.
- Scratchpad values (`ConcertScratchpad.h`) use their own simple type tag rather than `UObject` reflection. This keeps per-session state out of the GC graph; do not "upgrade" it to `UObject` storage.
- Uses MessageBus for transport to other clients. The primary transport is UdpMessaging.
- `FConcertLocalEndpoint` handles receiving and sending data for the local client. `FConcertRemoteEndpoint` is the remote peer in this session; it could be a server or a client.
- A heartbeat message is sent periodically to keep the connection alive. If endpoints do not see each other within a timeout period, they are assumed to no longer be valid and are removed.

## Dependencies

- Public: `Core`, `CoreUObject`, `MessagingCommon`. Private: `TraceLog`.
- Must not depend on `Engine`, `RHI`, or any editor module. The transport must be usable from every Concert host, including standalone tools and cook-time programs.

## Adding new code

- New serialization primitive that needs to appear inside Concert messages? Route through `ConcertTransportArchives.h` — do not read/write raw `FArchive` from message code.
- New per-endpoint state? `FConcertScratchpad`; the per-participant, per-session shape is already correct.
- New wire-level control flow (channels, priorities, reliability tiers)? Belongs here. Session-level concerns (participants, roles, admission) belong in `ConcertServer`/`ConcertClient`.

## Deviations

- `FConcertScratchpad` implements its own value-type tagging (`TScratchpadValue<T>`, `void* GetValuePtr()`) instead of using `UObject`/reflection. Reason: scratchpad entries are ephemeral per-session per-participant and must not participate in GC or reflection.

## See also

- `../Concert/README.md` — the session-protocol layer that consumes this transport.
- `Engine/Source/Runtime/Messaging/README.md` — the MessageBus runtime.
- `Engine/Plugins/Messaging/UdpMessaging/Source/UdpMessaging/README.md` — the primary UDP transport that carries MessageBus traffic between Concert peers.
