---
name: QuicMessagingTransport
purpose: 'MessageBus-shaped C++ wrapper around msquic and OpenSSL, split from QuicMessaging so exception-enabled third-party code stays quarantined from the bus-facing module'
status: experimental
---

## Status

This plugin is required to use with QuicMessaging.  Using QuicMessaging requires an orchestration system to coordinate TLS negotiated connections between sessions and is non-trivial to configure.

## Usage Notes

- Not a general-purpose QUIC library. Public headers (`QuicMessages.h`, `QuicNodeInfo.h`, `FMessageHeader`) hardcode MessageBus framing; another messaging type could reuse this layer only by duplicating what `QuicMessaging` already does. Treat this module as a private impl-split, not a reusable QUIC facade.
- Server TLS certificate and private key are supplied at runtime through `UQuicMessagingSettings` (`QuicServerCertificate`, `QuicServerPrivateKey`) or command-line (`-QUICMESSAGING_SERVER_CERTIFICATE=`, `-QUICMESSAGING_SERVER_PRIVATEKEY=`). Defaults are empty; a server started without credentials will fail to bind.
- Setting `bEncryption=false` still runs the TLS handshake and only switches payload framing to plaintext. Both peers must match or the connection fails. The mode relies on msquic's `QUIC_API_ENABLE_INSECURE_FEATURES`, defined in `QuicIncludes.h` — removing that define breaks the insecure path.
- Reliability is stream-ordered by construction and not exposed as a knob to bus callers. `FQuicMetaMessageContext` hardcodes `EMessageFlags::Reliable` for auth traffic; do not attempt to reintroduce lossy-delivery semantics.
- Linux and Win64 are the only supported platforms.

## Testing

No tests in this module. Behavior is validated indirectly via `QuicMessaging/Private/Tests`.

## Dependencies

Public: `Core`, `MsQuic`, `MsQuicRuntime`. Private: `Messaging`, `Networking`, `SSL`, plus `AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL")` for X.509 loading in `QuicIncludes.h`. Windows targets add `shlwapi.lib` and `crypt32.lib`.

The module deliberately owns *all* third-party network dependencies for the QUIC transport.

## Adding new code

- Do not add code to this module as it is experimental by nature and only provided as a reference implementation. 

## Deviations

- `bEnableExceptions = true` in the Build.cs. Reason: msquic's C++ callback surface uses exceptions to propagate errors from platform layers, and this module absorbs them so `QuicMessaging` can stay exception-free.
- `QuicIncludes.h` performs a `UI`/`UI_ST` macro dance around the OpenSSL includes to avoid clashing with UE's `UI` macro. Reason: OpenSSL headers use `UI` as a type name; include them anywhere else without this dance and TU compilation breaks. All OpenSSL access must go through this header.

## See also

- `../QuicMessaging/README.md` — the only real consumer; end-to-end usage and settings live there.
- `../../../../../Source/ThirdParty/MsQuic/` and the `MsQuic` runtime plugin — msquic DLL loader.
