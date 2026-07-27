---
name: UdpMessaging
purpose: 'Reliable and Unreliable UDP transport for MessageBus, providing multicast peer discovery and unicast segmented delivery between processes.'
status: production
---

## Usage Notes

- Messages can be sent using reliable or unreliable transport. When reliable transport is choosen end points must acknowledge the receipt.  UdpMessaging is a TCP-like transport but not a full TCP implementation.
- Wire-protocol version is `UDP_MESSAGING_TRANSPORT_PROTOCOL_VERSION` in `UdpMessagingPrivate.h`. Bumping it requires paired edits to `UdpSerializeMessageTask.cpp`, `UdpDeserializedMessage.cpp`, and the `SupportedProtocolVersions` list in `FUdpMessageProcessor::Init()`; anything older than v10 is rejected on the wire.
- `EUdpMessageSegments` and every `FUdpMessageSegment::F*Chunk` layout are wire-visible. Append new segment types at the end and gate new fields on `ProtocolVersion` — the `FV10_11` shim structs are the pattern for backward-compat reads.
- Default encoding `EUdpMessageFormat::CborPlatformEndianness` is not interoperable with standard CBOR parsers on little-endian hosts. External (non-UE) consumers must set both peers to `CborStandardEndianness`.
- Settings changes take effect only through `RestartServices()` — the bridge and tunnel tear down and rebuild rather than reconfigure in place. `ShutdownBridge()` deliberately sleeps `100 ms` after `Disable()` to drain sockets; do not shorten.
- Shipping builds strip the transport unless `ALLOW_UDP_MESSAGING_SHIPPING=1` is set on the target. Command-line `-Messaging` and `-UDPMESSAGING_TRANSPORT_ENABLE=` gate startup independently of the ini setting.
- The transport registers `INetworkMessagingExtension` under modular-feature name `"UdpMessaging"`. Tools should locate it via `IModularFeatures`, not by module handle.
- Tunnel code (`IUdpMessageTunnel`) is `PLATFORM_DESKTOP` only. Multicast defaults to `230.0.0.1:6666` (`UDP_MESSAGING_DEFAULT_MULTICAST_ENDPOINT`).
- This transport has many downstream consumers and changes to the udp processing loop need to be made with care to ensure compatibility first.
- UdpProcessing loop keeps serialization off the inbound and outbound process to prevent starvation of data.
- There are 4 main threads to consider. 1) Send thread. 2) Receive thread. 3) Udp Processing Thread. 4) Serialization thread.  The deserialization is done via a task thread that is scheduled on demand.  The purpose of these threads is to keep the entire processing of messages as non blocking as a lack of heart beat from an endpoint can mean that that endpoint is no longer available.
- Timeslicing is used on the UdpProcessing thread to keep large payloads from dominating smaller payloads.

## Testing

Three automation tests under `Private/Tests/` cover the segmenter, transport, and serialize task (`System.Core.Messaging.Transports.Udp.*`, `EngineFilter`). Multi-host interop is not covered in-tree — validated externally via the `MessageBusTester` plugin. The `EmptyLinkFunctionForStaticInitializationUdpMessagingTests` hook in `UdpMessagingModule.cpp` keeps the test TUs linked into monolithic targets; do not remove.

## Dependencies

`MessagingCommon` and `Settings` are `PrivateIncludePathModuleNames` / `DynamicallyLoadedModuleNames` so the transport loads in program targets that don't build editor.

`ProgramAllowList` in `UdpMessaging.Build.cs` restricts the module to 13 named programs (UnrealFrontend, UnrealInsights, UnrealMultiUserServer, LiveLinkHub, etc.). A program not on that list will silently fail to load the module — add it there rather than working around the guard.

## Adding new code

- New wire segment or field? Append to `EUdpMessageSegments`, gate the read on incoming `ProtocolVersion`, and extend `SupportedProtocolVersions`. Never renumber existing enumerators.
- New trace point? Add to `Internal/Trace/UdpMessagingTrace.h` — the header lives in `Internal/` (not `Private/`) specifically so `UdpMessagingInsights` can decode events. Keep it `UDPMESSAGING_API` and out of `Public/`.
- Do not surface through `UUdpMessagingSettings` unless the value needs to travel with cook/config or provides users with additional control over the transport layer.
- Touching processor threading? Be aware of the threading guarentees. Delegates suffixed `_UdpMessageProcessorThread` fire off the worker thread by contract. 
- Avoid adding assertions to the code handle edge cases appropriately and do not assume an edge case cannot occur.

## Deviations

- `FUdpMessageProcessor` uses `FUdpMessagingRangeChecklessHeapAllocator` (disables `RequireRangeCheck`) in hot paths. Reason: bounds checks were measurable in the segment reassembly loop.
- `FUdpMessageProcessor` inherits both `FRunnable` and (privately) `FSingleThreadRunnable`. Reason: single-threaded platform fallback still needs to drive processor state through the same interface.
- Message-plus-segment identity is packed via Szudzik pairing into a single `uint64` key. Reason: keeps reassembly-table hashing cheap; changing the pairing invalidates in-flight reassembly across a hot path.
- We maintain or own `FSocketSender`` such that we can handle error conditions in the transport layer and recover from those without bringing down the entire channel.  Built-in SocketSender does not provide that guarentee. 

## Performance Expectations

- The processor thread is the throughput ceiling for the transport. New per-message work on the worker path must fit within existing `UdpMessaging.MaxWindowSize`/`MaxOffloadSegments` budgets — additional sync points or heap traffic there directly regress multi-user session bandwidth. Additionally no part of the processing loop may dominate a particular part of the data pipeline.
- The processor is designed to handle small payloads and payloads of up to 2GB.  It is not currently possible to send payloads larger that 2GB.
- The processor has a limitation in that the data has to be copied multiple time per endpoint so there can be signifcant memory pressure for multiple large payload sends but those payloads are not allowed to dominate the entire pipeline as multiple systems depend on the single data channel for communication.

## See also

- `../../../../../Source/Runtime/Messaging/README.md` — bus and `IMessageTransport` contract this module implements.
- `../../../MessagingInsights/Source/UdpMessagingInsights/README.md` — Insights consumer of this module's trace events.
- `../../../MessagingDebugger/Source/MessagingDebugger/README.md` — live bus inspector.
- `../../../TcpMessaging/Source/TcpMessaging/README.md` — sibling unicast transport for scenarios without multicast.
