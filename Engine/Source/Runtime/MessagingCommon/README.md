---
name: MessagingCommon
purpose: 'Endpoint and message-handler helpers wrapping IMessageBus. These are the factory classes that will instantiate bus objects and the main way to work with Messaging module.'
status: production
---

## Usage Notes

- Payloads must be allocated with `FMessageEndpoint::MakeMessage<T>(Args...)` (raw `FMemory::Malloc` + placement-new); the bus takes ownership and frees them. Passing a stack- or `TSharedPtr`-owned struct will crash on dispatch.
- Endpoints subscribing on `ENamedThreads::AnyThread` **must** call `SafeRelease()` before the owning object dies — the handler critical section is only cleared through that path, and a late-firing handler on a torn-down receiver is the single most common regression this API produces.
- `FMessageEndpointBuilder::WithInbox()` forces `RecipientThread = AnyThread` regardless of any prior `ReceivingOnThread(...)` call; the inbox path overrides the explicit thread choice inside `Build()`.
- `FMessageEndpointBuilder`'s default constructor calls `IMessagingModule::Get().GetDefaultBus()` and is game-thread-only. Off-thread callers must construct with an explicit bus pointer.
- Handler filtering keys on `GetMessageTypePathName() == StaticStruct()->GetStructPathName()`. A handler for a base type will not fire on a derived-type message — subscribe once per concrete type.

## Testing

No tests here. Endpoint semantics are exercised by SessionServices, LiveLink, and every transport plugin.

## Dependencies

Public link deps are `Core` and `CoreUObject` only. `Messaging` is in `PublicIncludePathModuleNames` — headers include bus interfaces but no link edge exists. Downstream modules that ship endpoints must add `Messaging` to their own dependency list; forgetting this produces an unresolved-symbol error at link, not a header failure.

## Adding new code

- Header-only template or inline helper over `IMessageBus`? Add to `Public/`. `Private/` is intentionally a single stub TU and should stay that way.
- Does it need `.cpp` state or bus internals? Push it into the `Messaging` module rather than adding to this module. This is purely a factory module for consumers of Messaging.
- New attachment type? Model on `FFileMessageAttachment`. Do not pull in `Engine`, filesystem-editor modules, or async task helpers that are unavailable to program targets.

## Deviations

- `FMessageEndpoint` multiply-inherits `IMessageReceiver`, `IMessageSender`, `IBusListener`, and `TSharedFromThis`. Reason: bus dispatch keys on interface identity and endpoints must be shared-owned to survive off-thread delivery — collapsing these roles anywhere else would require rewriting dispatch.
- Endpoint inbox is a `TQueue<..., EQueueMode::Mpsc>`. Reason: many producers dispatch concurrently onto a single owning thread that drains via `ProcessInbox()`.

## See also

- `../Messaging/README.md` — the bus this module wraps.
- `../MessagingRpc/README.md` — RPC layer built on `FMessageEndpoint`.
- `../../../Plugins/Messaging/UdpMessaging/Source/UdpMessaging/README.md` — canonical example of a network module consuming this API.
