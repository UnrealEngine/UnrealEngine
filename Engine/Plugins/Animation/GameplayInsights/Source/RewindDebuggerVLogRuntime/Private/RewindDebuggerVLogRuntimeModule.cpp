// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerVLogRuntimeModule.h"
#include "Modules/ModuleManager.h"

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED
#include "Features/IModularFeatures.h"
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
#include "DebugDraw.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "VLogLabelPool.h"
#include "VisualLogger/VisualLogger.h"
#endif // UE_DEBUG_RENDERING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
namespace UE::RewindDebugger::VLog::Private
{
	// Top-N keep-nearest cap, applied at EndFrameSnapshot. Distinct from vislog.LabelPool.MaxSlots (per-frame reservation cap).
	int32 GMaxLabelsPerFrame = 256;
	FAutoConsoleVariableRef CVarMaxLabelsPerFrame(
		TEXT("vislog.MaxLabelsPerFrame"),
		GMaxLabelsPerFrame,
		TEXT("Max number of FVisualLogger immediate-render labels kept after the top-N keep-nearest cull; 0 disables (keep all)."),
		ECVF_Default);

	// Mirrors vislog.LabelsEnabled from the LogVisualizer module if available; defaults to enabled.
	// Cached via static on first call: the CVar lives in another module (LogVisualizer, editor-only) so the
	// pointer may stay null in cooked / standalone-game builds where LogVisualizer never loads.
	// A per-frame FindConsoleVariable() trips the IConsoleManager "many lookups" performance warning.
	// Matches the cache pattern in VisualLogEntryRenderer.cpp.
	int32 IsLabelsEnabledOrDefault()
	{
		static IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(UE::Debug::CVars::LabelsEnabledName);
		return CVar != nullptr ? CVar->GetInt() : 1;
	}

	// Read once at module startup. Runtime CVar changes do not resize.
	int32 ReadMaxSlotsCVar()
	{
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("vislog.LabelPool.MaxSlots"));
		return CVar != nullptr ? CVar->GetInt() : UE::RewindDebugger::VLog::GDefaultMaxLabelSlots;
	}
} // namespace UE::RewindDebugger::VLog::Private
#endif // UE_DEBUG_RENDERING_ENABLED

void FRewindDebuggerVLogRuntimeModule::StartupModule()
{
#if UE_DEBUG_RECORDING_ENABLED
	IModularFeatures::Get().RegisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &VLogExtension);
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
	using namespace UE::RewindDebugger::VLog::Private;

	// FVisualLogger lives in the Engine module and starts with no sinks; this is the canonical registration point.
	IModularFeatures::Get().RegisterModularFeature(IVisualLoggerImmediateRenderSink::GetModularFeatureName(), &ImmediateRenderSink);

	UE::RewindDebugger::VLog::GetLabelPool().Init(ReadMaxSlotsCVar());

	EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FRewindDebuggerVLogRuntimeModule::OnEndFrame_GameThread);
#endif // UE_DEBUG_RENDERING_ENABLED
}

void FRewindDebuggerVLogRuntimeModule::ShutdownModule()
{
#if UE_DEBUG_RECORDING_ENABLED
	IModularFeatures::Get().UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &VLogExtension);
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
	if (EndFrameHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		EndFrameHandle.Reset();
	}

	// FVisualLogger outlives this module on shutdown; unregister the sink before our member destructs.
	IModularFeatures::Get().UnregisterModularFeature(IVisualLoggerImmediateRenderSink::GetModularFeatureName(), &ImmediateRenderSink);

	UE::RewindDebugger::VLog::GetLabelPool().Reset();
#endif // UE_DEBUG_RENDERING_ENABLED
}

#if UE_DEBUG_RENDERING_ENABLED
void FRewindDebuggerVLogRuntimeModule::OnEndFrame_GameThread()
{
	using namespace UE::RewindDebugger::VLog;
	using namespace UE::RewindDebugger::VLog::Private;
	FLabelPool& Pool = GetLabelPool();

	// Primary kill switch: reset the pool so reservations do not accumulate across frames.
	if (IsLabelsEnabledOrDefault() == 0)
	{
		Pool.Reset();
		return;
	}

	// Single acquire-load: ViewOrigin / ViewProj / ActiveViewCount come from the same RT publish, so distance and frustum culls operate on the same frame.
	// TextMaxDistance / TextFontSize ride along for ergonomics.
	const UE::DebugDraw::FFrameContext FrameContext = UE::DebugDraw::CaptureFrameContext();
	const int32 MaxLabelsKept = FMath::Max(0, GMaxLabelsPerFrame);

	bool bOverflowed = false;
	Pool.EndFrameSnapshot(FrameContext, MaxLabelsKept, bOverflowed);

	// Drive ScreenSizePx from UE.DebugDraw.Text.FontSize so the CVar controls visible label size (same value used at bake).
	Pool.DrainViaShaderText(static_cast<float>(FrameContext.TextFontSize));

	// At-clamp transition flag: log only when the stuck-on overflow first happens (and again when it recovers and then re-occurs).
	// A frame-by-frame overflow used to spam Warning every tick until auto-grow caught up.
	static bool bWasOverflowingAtClamp = false;
	if (bOverflowed)
	{
		const int32 PriorCapacity = Pool.GetCapacity();
		const int32 GrownTo = Pool.AutoGrowIfNeeded(Pool.GetLastFrameDemand());
		if (GrownTo > 0)
		{
			// One log per growth episode (auto-grow only succeeds while there's headroom).
			UE_LOGF(LogVisual, Warning, "VLog label pool auto-grew %d -> %d (demand %d). Persist via vislog.LabelPool.MaxSlots in DefaultEngine.ini to skip startup growth.",
				PriorCapacity, GrownTo, Pool.GetLastFrameDemand());
		}
		else if (!bWasOverflowingAtClamp)
		{
			// First frame the pool is stuck at the clamp; subsequent frames stay quiet.
			UE_LOGF(LogVisual, Warning, "VLog label pool overflowed at clamp (demand %d > capacity %d). Excess labels dropped. (Suppressing further per-frame logs until recovery.)",
				Pool.GetLastFrameDemand(), PriorCapacity);
			bWasOverflowingAtClamp = true;
		}
	}
	else
	{
		// Clear the at-clamp transition flag so a future stuck-on episode logs once again.
		bWasOverflowingAtClamp = false;
	}

	// Telemetry: opt-in trace of pool occupancy so users can size MaxSlots / MaxLabelsPerFrame from real workloads without re-running.
	// IsLabelPoolLogStatsEnabled reads the same-module CVar-bound int directly (no per-frame IConsoleManager lookup).
	if (IsLabelPoolLogStatsEnabled())
	{
		UE_LOGF(LogVisual, Log, "VLog label pool: demand=%d kept=%d capacity=%d overflowed=%d",
			Pool.GetLastFrameDemand(), Pool.GetLastFrameKept(), Pool.GetCapacity(), bOverflowed ? 1 : 0);
	}
}
#endif // UE_DEBUG_RENDERING_ENABLED

IMPLEMENT_MODULE(FRewindDebuggerVLogRuntimeModule, RewindDebuggerVLogRuntime);
