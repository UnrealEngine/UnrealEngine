---
name: QuicMessaging
purpose: 'QUIC-backed MessageBus transport with mandatory TLS and explicit auth/cooldown/disconnect controls, aimed as a drop in replacement for UdpMessaging.'
status: experimental
status_remark: 'plugin lives under Plugins/Experimental and is `EnabledByDefault=false`; production-quality for the programs on its `ProgramAllowList` (LiveLinkHub, Multi-User)'
---

## Status

The use of QuicMessaging requires an orchestration system to coordinate the TLS side of the communication channel.  This is only provided as a reference implementation for TLS negotiated connections using msquic library and providing end to end communications across the public internet. 

## Usage Notes

- Runs as either client or server (`bIsClient`), not peer-to-peer like `UdpMessaging`. Symmetric configurations are unsupported.
- Supported platforms are Win64 and Linux. No other platforms are supported at this time.
- Mirrors some of the processing handling found in `UdpMessaging` but that also means that it inherits behavior from UdpMessaging that may not be ideal for QUIC based messaging.
- Endpoint GUID is regenerated inside `CreateEndpointGuid()` on every `StartupModule` and immediately `SaveConfig`'d — the persisted value is overwritten each launch. Do not rely on GUID stability across restarts.
- `EQuicMessageFormat` default is `CborPlatformEndianness` (non-portable). Choose `CborStandardEndianness` for cross-tool interop. JSON and TaggedProperty formats are `UMETA(Hidden)` legacy — do not use for new work.
- Auto-repair: on transport error a ticker retries `RestartTransport` up to `AutoRepairAttemptLimit` (default 10, 1 s cadence). Callers should not implement a second reconnect loop on top.
- Shipping stripped unless `ALLOW_QUIC_MESSAGING_SHIPPING=1` and `!IS_PROGRAM`. Two independent enable-flags exist: the `.uplugin` `EnabledByDefault` and `UQuicMessagingSettings::EnabledByDefault`. Both must be true for the transport to start in a given process.

## Testing

`System.Core.Messaging.Transports.Quic.QuicMessageTransport` under `EngineFilter` (`Private/Tests/`). The test source-comment warns "may take some minutes" — keep it out of fast smoke suites.

## Dependencies

Depends on `MsQuic` (plugin) and `QuicMessagingTransport` (`Public` dep, re-exports its headers). The transport half is split so the msquic C++ callback surface — which requires exceptions — stays quarantined from the bus-facing module.

`Public/Shared/` is added as a `PrivateIncludePath` so `QuicMessagingSettings.h` can be seen from `QuicMessagingTransport` in builds where `Engine` is not compiled.

## Adding new code

- Do not add code to this module as it is experimental by nature and only provided as a reference implementation.

## Deviations

- `LoadingPhase: PreDefault` and `Type: RuntimeAndProgram`. Reason: matches `UdpMessaging` so the transport is initialized before user startup code registers endpoints.

## See also

- `../QuicMessagingTransport/README.md` — lower-half module owning msquic and OpenSSL.
- `../../../Messaging/UdpMessaging/Source/UdpMessaging/README.md` — feature-comparable UDP transport; pick UDP unless the deployment specifically needs QUIC's TLS/auth/reliability.
- `../../../../../Source/Runtime/Messaging/README.md` — bus and `IMessageTransport` contract.
