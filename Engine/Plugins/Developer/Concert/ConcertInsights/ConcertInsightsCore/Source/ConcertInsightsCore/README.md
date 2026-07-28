---
name: ConcertInsightsCore
purpose: 'Shared message protocol and `FTraceControls` base class that orchestrates the start / stop of a distributed Unreal Insights trace across every peer of a Concert session.'
status: experimental
status_remark: 'time-correlation across peers is bounded by `FDateTime::UtcNow` precision (~400 ms); see `../../README.txt`'
---

## Status

The 400 ms cross-machine correlation floor is intrinsic to the current clock source and affects every downstream aggregation and visualization. A real fix requires a synchronized-clock protocol (PTP or similar) and a revision of `FConcertTrace_StartSyncTrace_Request` to carry the synchronized reference; treat this as a limitation, not a bug. Much of this code is an experiment and out of date. 

## Usage Notes

- Not a general extension surface. This module and its siblings implement one specific protocol; there is no intended pluggable message-type or transport surface for licensees.
- Instantiate `FTraceControls` subclasses through the `Make<TControls>()` template only. It invokes `SendInitEventIfNeeded()` after construction so that traces already running when the client / server boots still emit an init event. Bypassing the factory silently loses that event and breaks the Visualizer's peer discovery.
- Request handlers registered by `RegisterTraceRequestsHandler()` run on Concert's dispatch thread. `OnSynchronizedTraceStarted` / `OnSynchronizedTraceStopped` fire on the initiating thread, which is not guaranteed to be the game thread — subscribers must marshal to their own thread if needed.
- Call `OnLeaveSession()` when the local peer disconnects so pending trace state is torn down; leaving it dangling leaks the association between the peer's endpoint and the running trace.

## Dependencies

- Public: `Core`, `CoreUObject`, `Concert`. Private: `TraceLog`, `ConcertTransport`.
- Deliberately no dependency on `ConcertSyncClient` or `ConcertSyncServer`; those live in the client/server sibling modules.

## Adding new code

- Any new code? Not currently — this module needs to be revisited as a way of tracing messages between multiple clients before it grows.
- Editor-side behavior (status bar, session hooks)? That belongs in `ConcertInsightsClient`.
- Server-side forwarding or teardown? That belongs in `ConcertInsightsServer`.
- Trace-file parsing or timeline display? That belongs in `ConcertInsightsVisualizer` (note it must be edited in lockstep with message changes here).

## Deviations

- `FTraceControls::Make<TControls>()` calls a virtual method on the freshly constructed instance to seed the init event. This is a deliberate template factory rather than an ordinary constructor because that init event must be emitted after the derived type is fully constructed but before any request handler runs.

## See also

- `../../ConcertInsightsClient/README.md`, `../../ConcertInsightsServer/README.md` — the editor / program subclasses of `FTraceControls`.
- `../../ConcertInsightsVisualizer/README.md` — the Insights extension that consumes the `.utrace` files this protocol produces.
- `../../README.txt` — plugin-level setup and known-issues summary.
