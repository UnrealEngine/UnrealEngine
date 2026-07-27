---
name: MessagingRpc
purpose: 'Request/response RPC layer over MessageBus with retry, progress, and cancellation semantics'
status: production
---

## Usage Notes

- Default RPC timing lives in `MessageRpcDefines.h`: retry every `1.0 s`, hard timeout at `3.0 s` (`MESSAGE_RPC_RETRY_TIMEOUT`), progress-tick `0.1 s`, progress-update `0.25 s`. Each is `#ifndef`-overridable per translation unit; the defaults are what SessionServices and PortalRpc are validated against.
- **Timeouts fail silently.** On expiry the `TAsyncResult<FResult>` completes with a *default-constructed* `FResult`, not an error. Callers must treat "default result" as "possibly timed out" or wrap responses in a `TValueOrError` at the caller layer.
- `IMessageRpcClient::Connect` is one-server-per-client. A second `Connect` invalidates the prior server address and completes every pending call with the silent-timeout result.
- The client uses `WithCatchall()` and filters incoming messages by `IsChildOf(FRpcMessage::StaticStruct())`. Any USTRUCT derived from `FRpcMessage` that reaches the client is routed by `CallId` regardless of RPC type — do not derive non-RPC messages from that base.
- `SupportsDynamicReloading()` returns false. The client's ticker holds live promises; unloading would strand them.

## Testing

No tests here. Regressions surface through `Runtime/Portal/Rpc` (the primary in-tree consumer) and through session-service round-trips.

## Dependencies

Public link deps: `Core`, `CoreUObject`, `MessagingCommon`. `Messaging` is intentionally `DynamicallyLoadedModuleNames + PrivateIncludePathModuleNames` — the bus module is not on the link line so downstream RPC callers get the endpoint via `MessagingCommon` without a direct bus dependency.

## Adding new code

- New RPC type? It belongs in the caller's module, not here. Define `FMyRpcRequest`/`FMyRpcResponse` USTRUCTs derived from `FRpcMessage`, then `DECLARE_RPC(FMyRpc, FMyResult)`.
- Changing default retry/timeout? Prefer a per-caller `#define` before including the header. Editing `MessageRpcDefines.h` shifts the SLA for every RPC in the tree.
- New control-message shape (analogous to `FMessageRpcCancel`/`FMessageRpcProgress`)? Add a USTRUCT next to them and derive from `FRpcMessage` so the catchall router picks it up. Non-derived messages will not route.
- New server or client concrete class? `FMessageRpcServer` is exposed `MESSAGINGRPC_API` for out-of-module subclassing; keep the client half private.

## Deviations

- `FCall`/`TCall`/`TReturn`/`THandler` templates are declared inside the interface class bodies (`IMessageRpcClient`, `IMessageRpcServer`) rather than as free templates. Reason: subclassing the interface pulls the templates in without a second include, and keeps `Call<FMyRpc>(...)` syntax discoverable through the interface header.
- Silent-timeout semantics diverge from the `TFuture<TValueOrError<...>>` idiom used elsewhere in the engine. Reason: historical; changing it requires touching every RPC caller in the tree.

## See also

- `../MessagingCommon/README.md` — endpoint layer this module builds on.
- `../Portal/Rpc/` — primary in-tree consumer; canonical shape for defining RPC types with `DECLARE_RPC`.
- `../Messaging/README.md` — the underlying bus (dynamically loaded, not linked).
