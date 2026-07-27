---
name: Messaging
purpose: 'In-process message bus for pub/sub and point-to-point message passing between decoupled subsystems using UStruct messages'
status: production
---

## Usage Notes

- `IMessageBus::Send`/`Publish` take ownership of the payload pointer; callers must not free it or reuse a stack-allocated struct. Allocate through `MakeMessage<T>` (see `MessagingCommon`).
- Dead-letter and built-in authorization appear in the interface but are not implemented. There are no plans for authentication and those are deferred to the transport layer.
- `PLATFORM_SUPPORTS_MESSAGEBUS` is `!(WITH_SERVER_CODE && UE_BUILD_SHIPPING)`; shipping dedicated servers have no default bus and must not assume one is present.
- Endpoints receiving on `AnyThread` must call `FMessageEndpoint::SafeRelease()` before module unload — see `MessagingCommon`.
- Transports plug in through `IMessageTransport` paired with an `IMessageBridge`. New network integrations should also register `INetworkMessagingExtension` (modular feature) so tools can discover them without a compile edge.
- IMessageBus and surrounding classes in this module cannot be created directly. Use helpers in `MessagingCommon`.
- Users can annotate pub/sub messages using Annotations on the Publish/Send pipe. This is preferred mechanism for generically annotating data.
- The message bus is not aware of any of the transport code. For example, it has no idea that data is being sent over a socket layer.  
- The bus supports interception which can be used to coordinate delivery of messages in an environment that requires cross client synchronization. See `DisplayClusterMessageInterceptor`.  

## Testing

No in-module tests. The bus, tracer, and dispatch machinery are exercised end-to-end by transports (`UdpMessaging` under `System.Core.Messaging.Transports.*`) and by consumers such as SessionServices.

## Dependencies

Must depend only on `Core`, `CoreUObject`, `TraceLog`. Adding `Sockets`, `Networking`, `Engine`, Slate, or any rendering module here is a policy break — those live in transport plugins that implement `IMessageTransport`. The bus loads earlier than `Engine` at runtime and must remain usable from cook and programs where those modules are absent.

## Adding new code

- Bus-internal state or scheduling - `Private/Bus/` (router, dispatch task, subscription, tracer).
- Anything that crosses processes or the network? Not here — implement `IMessageTransport` in a separate module and pair with a bridge from `Private/Bridge/`.
- New extensibility point? Prefer widening `INetworkMessagingExtension` (modular feature, discoverable) over adding methods to `IMessageBus`; the latter breaks every existing bus subclass.
- New trace event? Route through `MessagingTrace.h` macros. `MessagingChannel` is consumed by `UdpMessagingInsights`.
- Editor-only? Gate with `WITH_EDITOR`; there is intentionally no editor sibling module.
- Avoid adding new EMessageFlags and use Annotations for annotating data.

## Deviations

- `FMessageAddress::GetTypeHash` uses `FCrc::MemCrc_DEPRECATED`. Reason: the hash is baked into on-wire GUIDs and swapping the algorithm breaks cross-version interop.
- `IMessagingModule::Get()` caches the module reference in a static under `#if PLATFORM_IOS`. Reason: platform module lookup cost was measurable in profiles.
- `SupportsDynamicReloading()` returns false. Reason: the bus holds live endpoint references across the process; unloading the module would leave dangling handlers.

## See also

- `../MessagingCommon/README.md` — endpoint and handler code; most consumers use it rather than talking to `IMessageBus` directly.
- `../MessagingRpc/README.md` — request/response layer built on MessagingCommon.
- `../../../Plugins/Messaging/UdpMessaging/Source/UdpMessaging/README.md` — reference `IMessageTransport` implementation.
- `../../../Plugins/Messaging/MessagingDebugger/Source/MessagingDebugger/README.md` — live viewer over `IMessageTracer`.
- `../../../Plugins/Runtime/nDisplay/Source/DisplayClusterMessageInterceptor/README.md` - implementation of message bus interceptor.
