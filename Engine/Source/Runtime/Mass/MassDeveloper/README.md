---
name: MassDeveloper
purpose: 'Trace-analysis backend for Mass: a TraceServices module that decodes the `MassTrace` event stream into a queryable provider of fragment/archetype/entity-event/region data for Unreal Insights and Rewind Debugger.'
status: experimental
status_remark: 'editor/program-only trace tooling; primary consumer (MassInsights) is Beta'
---

## Purpose

Despite the generic name, this module is narrowly the *consumer* (analysis) side of Mass tracing: it decodes the trace stream and never emits it. The producer side (the `UE_TRACE` events and the `MassTrace` logger) lives in `MassEntity` (`Engine/Source/Runtime/MassEntity/Private/MassEntityTrace.cpp`), a sibling of the `Mass/` folder rather than a module under it.

## Status

Editor- and Program-only trace-analysis tooling. It has no in-tree tests and its primary consumer, the MassInsights plugin, is Beta; treat the public surface as still settling.

## Usage Notes

- The entire module - including every public type in `Public/Trace/MassTraceTypes.h` - compiles to an empty stub unless `UE_MASS_TRACE_ANALYSIS_ENABLED` is 1, which `IsMassTraceAnalysisEnabled` sets only for Desktop Editor or Program targets. The macro is always defined (1 or 0); consumers must `#if`-guard every reference to this module's types, or they break non-editor/non-desktop builds.
- The supported entry points are the free functions in `UE::Mass::Trace` (`ReadMassTraceProvider`, `EditMassTraceProvider`, `GetProviderName`, `SetupMassTraceAnalysis`). `FMassTraceProvider`/`FMassTraceAnalyzer` are private. Hold a `TraceServices` read/edit scope lock for the access; the provider mutates as analysis streams in.
- `GetUpdateCounter()` is the change-detection signal for UI: it increments when region data or entity events are added during a live analysis, so widgets can poll rather than re-read every tick.
- `FEntityEventRecord` carries two non-interchangeable time domains: `Time` (recording/elapsed time, freezes on pause - the Rewind Debugger scrub domain) and `ProfileTime` (wall-clock, for frame-index resolution). New event-consuming UI must pick the right one deliberately.

## Testing

No in-tree tests. The analyzer is exercised end-to-end by loading Mass-traced sessions in Unreal Insights / Rewind Debugger (via the MassInsights plugin and MassEntityEditor); correctness is trace-format- and timing-shaped rather than unit-testable.

## Dependencies

- Keep the module lean enough to load in lightweight Program/analysis targets: do not add `Engine`, Mass-runtime, or UI/Slate dependencies, and gate any new public dependency behind `IsMassTraceAnalysisEnabled` the same way `TraceServices` is.
- The `MassTrace` logger name and the event schemas routed in `FMassTraceAnalyzer` are an implicit contract with the producer in `MassEntity`; changing field names/types on one side without the other desyncs analysis silently.

## Adding new code

- Adding a model for a new traced Mass concept? It is a two-sided change: declare and emit the event in `MassEntity`'s trace logger, then add the route + `OnEvent` decode in `FMassTraceAnalyzer` and the storage/accessor on `IMassTraceProvider`/`IEditableMassTraceProvider` in `Public/Trace/MassTraceTypes.h`. A field added on one side only is silently dropped.
- Is the type read by an Insights/Rewind UI client? Then it belongs on the public interfaces in `MassTraceTypes.h`, behind `UE_MASS_TRACE_ANALYSIS_ENABLED`. Analyzer/provider internals stay in `Private/Trace/`.
- Storing streamed per-event data on the provider? Use session-lifetime `TPagedArray` as the existing event/region logs do, and intern strings via `Session.StoreString`, so storage follows the analysis session rather than ad-hoc heap containers.
- Tempted to add a Mass-runtime, Engine, or UI dependency? Don't - that inverts the layering; push UI-facing work up into the consuming modules.

## See also

- `Engine/Source/Runtime/MassEntity` - producer side; defines the `MassTrace` logger and event schema this module parses.
- `Engine/Plugins/MassInsights/Source/MassInsightsUI` - primary consumer; Insights timing-track and table UI built on `IMassTraceProvider`.
- `Engine/Source/Editor/MassEntityEditor` - consumer; Rewind Debugger entity tracks on the same provider.
