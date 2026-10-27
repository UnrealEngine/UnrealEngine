---
name: 'VerseInput'
purpose: 'Implements the `/Verse.org/Input` Verse API (UEFN/Fortnite Creative player input): Enhanced Input on the client, bridged to server-side Verse through a replicated component on the PlayerState of each player'
status: 'production'
status_remark: 'the ControlInput_Deprecated module is a frozen compatibility shim for the old /UnrealEngine.com/ControlInput API'
---

## Purpose

Two modules under `Source/`:

* `VerseInput` — the live module. `Source/VerseInput/Verse/*.native.verse` declares `/Verse.org/Input` (`player_input`, `input_events`, input-method/device introspection, viewport project/deproject, and the curated `Input.UI` / `Input.Gameplay` mapping-asset constants); the C++ is the replication machinery beneath it.
* `ControlInput_Deprecated` — the old `/UnrealEngine.com/ControlInput` surface. Its public Verse surface is marked `@deprecated`, and the C++ is a thin subclass of the live module's shared `UVerseReplicatedInputDataComponent` base. It exists only so published islands keep working; add nothing here.

## Status

`ControlInput_Deprecated` still ships as a Runtime module because published islands reference it, but it is frozen: new work goes in `VerseInput` only. Inside the live module, `predicts_input_events` / `GetPredictsInputEvents` are deprecated no-op shells kept for source compatibility — `input_events` now carries `<predicts>` directly.

## Usage Notes

* The Verse surface is `VerseScope.PublicAPI`: a `<public>` symbol in a `.native.verse` file here is creator-facing UEFN API, effectively permanent, and must be gated with `@available{MinUploadedAtFNVersion := ...}` for the FN release it first ships in. The C++ now sits under unrestricted `Engine/Plugins/Verse`, but it still depends on NotForLicensees code, so its binaries stay in a `NotForLicensees` subfolder (see Dependencies).
* Verse gameplay code executes on the server while input exists only on clients. `UVerseReplicatedInputDataComponent` bridges the gap: client→server input batches over an unreliable RPC (aggregated per tick; cadence from `VerseInput.ReplicationFrequency`, default every frame), server→client IMC add/remove over reliable Client RPCs, and trigger-binding masks through a replicated push-based `FFastArraySerializer`. Non-`<predicts>` subscribers therefore see round-trip latency; `input_events` is `<predicts>`-enabled and additionally dispatches locally on the client once the predicts runtime materializes the container.
* `verse::player_input` is a component on the player's PlayerState, created by the first `GetPlayerInput` call (server only). The PlayerState is always relevant, so every client has a copy for every player; the `input_events` managed-object handler in `VerseInputModule.cpp` depends on that to resolve containers on any client. Only the copy whose owning controller is local binds input and sends it to the server (`IsLocallyControlled`); the trigger bindings replicate owner-only, and other clients' copies only poll for an owning controller every 0.25 s. The deprecated ControlInput component still lives on the PlayerController.
* Other clients' copies are simulated proxies for the player's input, so `<predicts>` code sees every player's input on every client.
  * The server forwards each input it raises on the player's `input_events` (unless a Scene Graph subscriber consumed it) over an unreliable multicast, `MulticastSimulatedProxyInputs`. `verse.input.simproxy.Forward` turns this off.
  * To save bandwidth, it sends only edge events, value changes, and a heartbeat for a held input (`verse.input.simproxy.HeartbeatSeconds`, 0.1 s). The heartbeat only repeats an input the owner is still reporting.
  * A proxy does not run Enhanced Input for the player. It raises the value and phase the owner's triggers and modifiers produced, through the same dispatch as the server.
  * The server marks an input as streaming when the owner raises the same phase again within 0.1 s, such as a held Down trigger or a moving axis. A proxy keeps raising a streaming input at its last value, once per server frame, until new input arrives.
  * While forwarding is on, the owner reports the release (`Completed`, `Canceled`) of every action Verse listens to, even when nothing subscribes to it, so a proxy ends a held input when the owner lets go.
  * If every copy of a release is lost, a streaming input that stays silent for `verse.input.simproxy.ReleaseSeconds` (0.5 s) is released by the proxy with a `Completed`. Any other input waits for the owner's release.
  * Releases are repeated at the next heartbeats (`verse.input.simproxy.ReleaseResends`, 2), since the multicast is unreliable. A sequence index on each forward lets a proxy apply a repeat once and drop older forwards.
  * A reset (`Server_RequestResetVerseInputState`) or the owning controller going away sends a silent release for every held input. Proxies drop these without raising them, because the server's Verse raised nothing either.
  * To keep Verse's view consistent after lost packets, a proxy raises a missing `Started` before an `Ongoing`, ends a held activation when a new `Started` arrives, and swallows the owner's release of an activation it already ended.
  * A proxy cannot know a trigger's cadence. A Pulse trigger's repeated `Triggered` reaches it at the heartbeat rate and is extrapolated like a held Down trigger.
* The component follows its owning controller rather than assuming a fixed one (`RefreshOwningController`): on a client the controller reference can arrive after the component, and Fortnite's Battle Royale reconnect hands a kept PlayerState to a new controller. A replacement controller gets the active mappings re-sent and the server's send state reset.
* Enhanced Input only: the component `check()`s that the PlayerController's input component class derives from `UEnhancedInputComponent`. Legacy `UPlayerInput` bindings are unsupported.
* `input_action` / `input_mapping` assets must be in the global asset replication list (created via `MakeAsset` or exposed through the asset digest); `GetInputEvents` raises a Verse runtime error naming the action otherwise. Axis2D actions surface as `vector3`, since Verse had no approved vector2 type when this shipped.
* Verse cannot specify IMC priority per call; Verse-added mappings take the `VerseInput.InputMappingDefaultPriority` CVar default.
* The `Input.UI.*` / `Input.Gameplay.*` constants hard-reference `/Game/Input/EnhancedInput/...` assets: the plugin lives under `Engine/` but only functions inside Fortnite.
* `ProjectWorldToViewport` / `DeprojectViewportToWorld` require a `UVerseViewportReplicationComponent` on the PlayerController; this plugin never attaches one — the consuming game must. Server-side math runs on a client-replicated view snapshot (`Verse.Viewport.ReplicationFrequency`, default 0.1 s), so results trail the client's camera by up to that interval plus latency. Screen-space units are centimeters with client-replicated DPI scale, matching Scene Graph UI.

## Testing

* Automation specs live in the VersePrototypes project's `VerseInputTests` plugin (`Verse.Input.*`: replication, resend, Scene Graph dispatch and lifetime, PlayerState ownership, simulated-proxy forwarding). Latency is exercised by the NotForLicensees `VerseInputPerfTesting` plugin (`AInputTestSuite` + `FInputSimulator` + `epic_internal` Verse reporting hooks), driven from Blueprint rather than CI.
* `VerseInput_TestPredictsPing` (`epic_internal` Verse function) confirms `<predicts>` code ran on both server and client by logging net mode to `LogVerseInput`.

## Dependencies

* NotForLicensees dependencies: both modules link the `EntityCore` module and the plugin enables `EntityActor`, both NotForLicensees, so both `.Build.cs` files set `BinariesSubFolder = "NotForLicensees"`. Any unrestricted module that links `VerseInput` needs the same (CadenceSceneGraph does): UBT refuses to build an engine-only target whose binary sits in a less restricted folder than its inputs.
* `SetupIrisSupport` in both `.Build.cs` files is load-bearing — the replicated binding data is an `FFastArraySerializer`, and under Iris replication (which Fortnite uses) its pre/post-replication notifies require Iris support compiled in.
* Dependency direction between the modules is one-way: `ControlInput_Deprecated` → `VerseInput`, never the reverse.

## Adding new code

* New creator-facing input API? → `Source/VerseInput/Verse/*.native.verse` with an `@available{MinUploadedAtFNVersion}` gate; never `ControlInput_Deprecated`.
* Changing the event set on `input_events`? The server dispatch switch (`InputMappingActionTriggered`), the client subscription mask (`GetTriggerEventMask`), and the predicts trigger registration (`ServerAddEventTriggers` in `VersePlayerInput.cpp`) must change together — a missed one silently never fires.
* C++ needed by game code (components, delegates, structs)? → `Public/`. Verse binding classes and the input modifiers stay `Private/`; the `.native.verse` files, not `Public/`, are the module's real API surface.
* New per-frame client→server data? Extend the aggregated-input flush (`ClientAddAggregatedInput` / `ClientSendAggregatedInput`) rather than adding another RPC — the path already pays one RPC per buffered action per tick.

## Performance Expectations

* `UVerseReplicatedInputDataComponent` ticks every frame on the server for every player and on each client for its own player, even while paused (`bTickEvenWhenPaused`, `TG_PostPhysics`, and after the owning player controller's tick so input is evaluated before it replicates). On a client, every other player's copy ticks every 0.25 s, or every frame while it holds a forwarded input. Keep per-tick work proportional to changed state, and preserve the value-coalescing of `Ongoing` events in the aggregation path and of unchanged held inputs in the forwarding path: forwarding costs one entry per (player, client) pair per change or heartbeat: about ten entries a second per pair for an unchanged held input, but one per server frame for an axis whose value keeps changing.
* `UVerseViewportReplicationComponent` ticks on clients only (`TG_PostUpdateWork`, never on dedicated servers), throttled to the `Verse.Viewport.ReplicationFrequency` cadence — size per-snapshot work to that budget, not per-frame.

## See also

* `Engine/Restricted/NotForLicensees/Plugins/Verse/VerseInputPerfTesting` — test harness measuring this plugin's end-to-end input latency.
* `Engine/Restricted/NotForLicensees/Plugins/Verse/VerseUI` — downstream plugin; its pointer/touch UI input rides the `Input.UI` mappings exposed here.
