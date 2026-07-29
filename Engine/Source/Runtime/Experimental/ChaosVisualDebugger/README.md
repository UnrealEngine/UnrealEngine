---
name: 'ChaosVDRuntime'
purpose: 'Runtime data-capture layer for the Chaos Visual Debugger: records physics simulation state (particles, collisions, constraints, queries) over UE Trace for offline playback in the ChaosVD tool.'
status: production
---

## Purpose

`FChaosVDRuntimeModule` is a Chaos-specific wrapper over `UE::TraceBasedDebuggers::FRuntimeModule`: it names the debugger (`ChaosVD`), owns the periodic full-capture ticker, and fans recording lifecycle events out to Chaos systems via delegates. The bulk of the module's surface is the `Public/DataWrappers/` `USTRUCT`s — the serialization contract shared with the read side.

The module records; it does not visualize. The recorded data is consumed by Chaos Visual Debugger which is the frontend visualiser

## Status

The whole module is gated on `WITH_CHAOS_VISUAL_DEBUGGER`. A large slice of the public API (`FChaosVDTraceDetails`, `EChaosVDRecordingMode`, `EChaosVDTransportMode`, `Chaos::VD::FRelayTraceWriter`, the relay/trace-status delegates, and several `FChaosVDRuntimeModule` accessors) is deprecated at 5.7/5.8 in favour of the equivalent `UE::TraceBasedDebuggers` types. New code must target the `UE::TraceBasedDebuggers` surface directly; the `Chaos::VD` / `FChaosVD*` shims exist only to carry existing callers across the migration.

## Usage Notes

- Consumers must not add `ChaosVDRuntime` to `.Build.cs` by hand. Call `SetupModuleChaosVisualDebuggerSupport(Target)`, which adds the dependency and defines `WITH_CHAOS_VISUAL_DEBUGGER` consistently.
- A Chaos subsystem that wants its own state included in the periodic full capture registers through `RegisterFullCaptureRequestedCallback` and emits via trace macros; it does not call into the module per frame. Full captures fire on the game thread on the `p.Chaos.VD.TimeBetweenFullCaptures`.
- The `ChaosVDChannel` trace channel is force-disabled at startup unless auto-recording is active, and is driven by the module thereafter — consumers should not toggle it directly.
- `RecordingStartedDelegate` then `PostRecordingStartedDelegate` broadcast in that fixed order on start; subscribe to the post-delegate for work that depends on all first-pass start handlers having already run.

## Testing

No in-tree automation tests. Correctness of a capture is validated manually by replaying it in the ChaosVD tool. A change to any `Serialize` function or serialization macro is a change to the read/write wire contract and must be checked against the tool end-to-end.

## Dependencies

- Deliberately no `Chaos` / `ChaosCore` dependency. The data wrappers are plain reflected structs, independent of the physics runtime; the dependency runs the other way — Chaos and other recorders include this module to describe their data. Keep it that way so recorders can link the wrappers without pulling in the solver.
- `TraceBasedDebuggers` is the transport/relay substrate and the destination of the ongoing API migration; route new transport-level work through it rather than re-implementing here.

## Adding new code

- Recording a new physics data type? Add a `USTRUCT` wrapper under `Public/DataWrappers/` (new header per data family, e.g. a new constraint type; extend an existing file only for a close variant), give it a `Serialize(FArchive&)` and a `CVD_IMPLEMENT_SERIALIZER`, then emit it from the recorder side over trace.
- Wrapper types are `USTRUCT`/`UPROPERTY` even though this is runtime capture: the read side reflects on them. A plain C++ struct with no reflection does not belong in `DataWrappers/`.
- Public vs Private: the wire types and the module/delegate surface consumers need go in `Public/`; anything only the module itself uses stays in `Private/`. There is no `Internal/` surface.

## Deviations

- `DelegatesRWLock` is `FTransactionallySafeRWLock`, not `FRWLock`. Reason: recording commands and ID generation run inside AutoRTFM transactions (`UE_AUTORTFM_ONCOMMIT` / `UE_AUTORTFM_OPEN`), so the lock guarding the delegate lists must be transaction-safe.

## See also

- `Engine/Plugins/ChaosVD` — the ChaosVD editor tool/plugin that reads and visualizes the traces recorded here.
- `Engine/Source/Runtime/Experimental/TraceBasedDebuggers` — base runtime this module skins and the target of the deprecation migration.
- `Engine/Source/Runtime/Experimental/Chaos` (`Private/ChaosVisualDebugger/`) — where the physics runtime actually drives the capture hooks and emits the wrappers defined here.
