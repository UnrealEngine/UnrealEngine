---
name: 'AsyncMessageSystem'
purpose: 'Per-world message bus keyed on gameplay tags: queue a USTRUCT payload from any thread and each listener receives it at the tick group, named thread, or task priority it chose when binding'
status: 'experimental'
status_remark: 'IsExperimentalVersion=true, EnabledByDefault=false in the .uplugin'
---

## Usage Notes

- The gameplay entry point is `UAsyncMessageWorldSubsystem::GetSharedMessageSystem(World)`. Subsystem creation is gated by `UAsyncMessageDeveloperSettings` (Config=Game): on by default for game/PIE worlds, off for editor worlds — editor-world code silently gets no subsystem unless `bEnableWorldSubsystemInEditor` is set.
- Nothing is delivered on the sender's callstack. Bind, unbind, and queue all defer; callbacks fire when the queue for the listener's `FAsyncMessageBindingOptions` is processed — on the game thread for tick-group bindings (`TG_PrePhysics` through `TG_PostUpdateWork`), or through `UE::Tasks` for named-thread and task-priority bindings: a worker for task-priority and `AnyThread` bindings, the named thread itself for game/render/RHI-thread bindings. The listener picks the thread, not the sender.
- Message ids are gameplay tags and broadcasts walk the tag hierarchy: a listener bound to `a.b` also receives `a.b.c`, with `GetMessageSourceId()` carrying the original leaf. Constructing an `FAsyncMessageId` from an `FName` with no registered tag trips an ensure.
- Payloads must be USTRUCTs; they are copied into an `FInstancedStruct` once per distinct binding-option queue the message lands in. Queued copies are GC-referenced by the message store, but listeners are held weakly by design — the system never keeps a listener alive, and listeners bound with a weak owner self-unbind once that owner dies.
- `QueueMessageForBroadcast` returns false when nothing is bound to the message or its parent tags (the message is dropped, not queued); treat that as a legitimate outcome, not an error.
- Senders and listeners only meet on the same `FAsyncMessageBindingEndpoint`; passing none means the system's default endpoint. `UAsyncMessageBindingComponent` provides a per-actor endpoint created in `InitializeComponent` (its constructor sets `bWantsInitializeComponent = true` so the endpoint exists by BeginPlay). Subclasses must keep that flag set, or `GetEndpoint()` stays null and script bindings silently fall back to the world default endpoint.
- All listener callbacks of a system run while holding its `MessageListenerMapCS`, so concurrent processing of different binding queues serializes: one slow listener stalls every other queue in that system (and the game thread, for tick-group bindings). Keep callbacks short and move heavy work to your own task.
- With `AsyncMessageSystem.UseTaskSyncManager` (default true), tick-group processing is scheduled on demand through `FTaskSyncManager` sync points; the sync-point registrations are global and refcounted because multiple worlds and their message systems overlap during level transitions. With the CVar off, the per-group tick functions register on the world's persistent level and tick every frame.
- A message system created outside the subsystem must come from `FAsyncMessageSystemBase::CreateMessageSystem<>` (the constructor is protected so `Startup()` cannot be skipped) and must have `Shutdown()` called before destruction — the destructor ensures on this. `UAsyncMessageWorldSubsystem::OnShutdownMessageSystem` is the hook for tearing down bindings when a world goes away.
- Because dispatch is far from the queue site, `ENABLE_ASYNC_MESSAGES_DEBUG` (on for editor and non-shipping builds; overridable via `PublicDefinitions` in a game Build.cs) plus the "Async Messages | Debug" developer settings can log or record queue-site callstacks, or break when selected message ids are queued.
- Blueprints can only bind to async messages for different game thread tick groups, not for different thread IDs.

## Testing

- Automation tests live in `Source/AsyncMessageSystem/Private/Tests/AsyncMessageSystemTests.cpp` under `AsyncMessagePassing.*`, driven by a synchronous `FTestMessageSystem` that pumps queues manually instead of relying on world ticking.
- The multithreaded queue/bind/sequence tests are `StressFilter` and skipped by default smoke passes — run them explicitly when touching the bind, queue, or dispatch paths.
- Tests that create a `UWorld` are deliberately `EngineFilter`, not smoke: smoke tests can execute during engine pre-init, before `UWorld::CreateWorld` is safe.

## Adding new code

- New scheduling or delivery policy? Subclass `FAsyncMessageSystemBase` and implement `PostQueueMessage` to kick processing for the queued binding options; `FAsyncGameplayMessageSystem` is the reference implementation.
- Touching bind/unbind/queue? These are called from arbitrary threads. Follow the deferred-mutation pattern: enqueue to the MPSC queues and let `PreProcessMessagesQueue` apply changes under `MessageListenerMapCS`; never mutate listener arrays synchronously. Binding or unbinding from inside a listener callback must keep working (covered by the `Binding.NestedMessage` and `UnBinding.BeforeBindingFinishes` tests).
- Adding a script-facing wrapper (async action, function library)? Those live in `Private/`; `Public/` is the exported C++ surface. Keep new script-only types private.

## Deviations

- `UnsafeTypeCastWarningLevel = Error` in `AsyncMessageSystem.build.cs`, stricter than the engine default. Reason: the plugin opted into truncation-warnings-as-errors from inception; keep new code clean rather than relaxing the setting.

## See also

- `Engine/Plugins/GameplayMessages` — synchronous game-thread message router (`UGameplayMessageRouter`, with replication support); prefer it when delivery must happen immediately on the sender's callstack, and this plugin when delivery must defer or cross threads.
