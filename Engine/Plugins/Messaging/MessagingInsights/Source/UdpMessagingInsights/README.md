---
name: UdpMessagingInsights
purpose: 'Unreal Insights extension that visualizes MessageBus traffic emitted by UdpMessaging as per-node timing tracks'
status: experimental
---

## Usage Notes

- Loads only inside standalone `UnrealInsights.exe` (`SupportedPrograms: ["UnrealInsights"]`, `ProgramAllowList: ["UnrealInsights"]`). The plugin is `EnabledByDefault=false` — enable per project or through the Insights session UI.
- Consumes `MessagingChannel` events named `UdpMessaging.DiscoveredNode`, `UdpMessaging.MessageSummary`, `UdpMessaging.MessageTypeInfo`, and `UdpMessaging.MessageLifecycle`. The `RouteId_*` values in `FUdpMessagingAnalyzer::OnAnalysisBegin` must stay ordinally aligned with the producer — changing them independently breaks trace analysis silently.
- Designed to only work with UdpMessaging plugin. 
- Only extends the Timing Profiler tab (`FInsightsManagerTabs::TimingProfilerTabId`). Every extender callback early-outs for other tabs; do not attempt to attach views elsewhere without following the Timing pattern.
- Registers two modular features on startup: `TraceServices::ModuleFeatureName` (`FUdpMessagingTraceModule`, display name `"UdpMessaging"`) and `UE::Insights::Timing::TimingViewExtenderFeatureName`. Both must remain registered together — the timing extender depends on the trace module's analyzer.

## Testing

None in-tree. Regressions surface as missing tracks or misaligned event route IDs in a live Insights session.

## Dependencies

No `Public/` folder exists — the module deliberately exports nothing. Code outside `UnrealInsights` must not attempt to link this module.

Includes `UdpMessaging/Internal/Trace/UdpMessagingTrace.h` to decode `EUdpMessageLifecycleEvent`; that header lives in `Internal/` (not `Private/`) specifically so this module can see it. 

## Adding new code

- New trace event type? Three-step contract: (1) add an enumerator to `EUdpMessageLifecycleEvent` in the producer, (2) emit in `UdpMessaging/Internal/Trace/UdpMessagingTrace.cpp`, (3) add a `RouteId_*` and a case in `FUdpMessagingAnalyzer::OnEvent`. Skipping the analyzer step drops events silently.
- UI-layer code? Timing-track drawing and filter menu → `UdpMessagingTimingTrack.*` / `UdpMessagingTimingViewSession.*`. Data model → `UdpMessagingTraceProvider.*`.
- New per-session state? Follow the existing `TPimplPtr` (`MakePimpl`) pattern so TU dependencies stay contained.

## Deviations

- Namespaced under `UE::MessagingInsights` rather than `UE::UdpMessaging`. Reason: the module is Insights-side and follows `TraceInsights` naming conventions rather than the producer's.
- Module registration name is `TraceModule_UdpMessaging` with display name `"UdpMessaging"`. That display name is what appears in the Insights modules dropdown; changing it is a user-visible break.

## See also

- `../../../UdpMessaging/Source/UdpMessaging/README.md` — event producer; keep route IDs and event enums in lockstep.
- `../../../../../Source/Runtime/Messaging/README.md` — defines `MessagingChannel` in `MessagingTrace.h`, the underlying trace channel.
- `../../../MessagingDebugger/Source/MessagingDebugger/README.md` — live in-process bus viewer; complementary to this post-hoc trace tool.
