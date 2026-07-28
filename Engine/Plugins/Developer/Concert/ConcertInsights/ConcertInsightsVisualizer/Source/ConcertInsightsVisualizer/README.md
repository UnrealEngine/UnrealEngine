---
name: ConcertInsightsVisualizer
purpose: 'Unreal Insights extension that discovers Concert peer `.utrace` files from init events, aggregates them across machines, and adds Concert-specific tracks to the timing view.'
status: experimental
status_remark: 'requires `Insights.Concert.EnableGameThreadAggregation=true` at Insights launch; parses trace bytes and does not link Concert runtime'
---

## Status

Message parsing and event routing are hard-coded in the protocol analyzer; adding a new Concert message means editing this module in lockstep with `ConcertInsightsCore`. This module is not intended as an extension point.

Much of this code is an experiment and should be re-reviewed before making modifications.

## Usage Notes

- Enabled by adding `+ProgramEnabledPlugins=ConcertInsightsVisualizer` to `Engine/Programs/UnrealInsights/DefaultEngine.ini`, then launching Insights with `Insights.Concert.EnableGameThreadAggregation=true` (the cvar is required for the aggregation path even to be reachable).
- Peer discovery relies on `CONCERT_TRACE_INIT` events written by every peer; the module locates sibling `.utrace` files by the endpoint identities recorded there. Move or rename one and the aggregation is silently incomplete — do not.
- Cross-machine correlation inherits the 400 ms floor described in `../../README.txt` and `../../ConcertInsightsCore/README.md`. Displayed timelines can shift by up to that margin across peers.

## Testing

- `Tests/TimeSyncUtils.spec.cpp` covers the peer-timestamp correlation utility (Catch2). End-to-end aggregation is validated by opening real captures (e.g. from `CitySample` + Multi-User) and inspecting the timing view.

## Dependencies

- Private: `TraceAnalysis`, `TraceServices`, `TraceInsights`. Notably absent: `Concert`, `ConcertSyncClient`, `ConcertSyncServer`. This module deliberately consumes serialized trace bytes only, so an Insights install without Concert runtime can still open Concert traces.

## Adding new code

- Any new code? Not currently — this module needs to be revisited as a way of tracing messages between multiple clients before it grows.
- Visualizing a new Concert message? That requires lockstep edits here and in `ConcertInsightsCore` (see Status); plan both together.
- Anything that links the Concert runtime? Wrong module — this module parses trace bytes only and must stay free of Concert runtime dependencies.

## Deviations

- Zero dependency on the Concert runtime plugin. Traces are byte-parsed rather than re-materialized through Concert types. Reason: Insights ships and updates independently of Concert; coupling would tie its release cadence to Concert protocol churn.

## See also

- `../../ConcertInsightsCore/README.md` — the message definitions this module parses.
- `../../README.txt` — plugin-level setup and known limitations.
