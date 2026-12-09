// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VLogRenderingActor.h"
#include "Misc/CoreDelegates.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RewindDebuggerVLogSettings.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerUserSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VLogRenderingActor)

AVLogRenderingActor::AVLogRenderingActor(const FObjectInitializer& ObjectInitializer)
{
	if (HasAnyFlags(RF_ClassDefaultObject) == false)
	{
		// Deliberately NOT a ShaderPipeline timeline source: the module-level "VisLog" dispatch fires BEFORE
		// FRewindDebuggerVLog::OnShowDebugInfo in the same broadcast (multicast delegates invoke in reverse registration
		// order), so its once-per-frame emission would always read the shapes this actor has not been fed yet.
		// FRewindDebuggerVLog emits this actor's aggregation directly after populating it.
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &AVLogRenderingActor::OnEndFrame);
	}
}

AVLogRenderingActor::~AVLogRenderingActor()
{
	if (HasAnyFlags(RF_ClassDefaultObject) == false)
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	}
}

void AVLogRenderingActor::OnEndFrame()
{
	DebugShapes.Reset();
}

void AVLogRenderingActor::AddLogEntry(const FVisualLogEntry& Entry)
{
	GetDebugShapes(Entry, false, DebugShapes);
	MarkComponentsRenderStateDirty();
}

void AVLogRenderingActor::IterateDebugShapes(TFunction<void(const FTimelineDebugShapes& Shapes)> Callback)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_RewindDebugger_IterateDebugShapes);

	// Non-destructive: Reset happens at OnEndFrame so the legacy scene-proxy rebuild and FRewindDebuggerVLog's direct emit walk the same snapshot.
	Callback(DebugShapes);
}

bool AVLogRenderingActor::MatchCategoryFilters(const FName& CategoryName, ELogVerbosity::Type Verbosity) const
{
#if UE_DEBUG_RENDERING_ENABLED
	// Matches FRewindDebuggerVLog::MatchCategoryFilters: the display "Filter by verbosity" toggle gates only the verbosity cap; the per-category render enable (bShouldRender) always applies.
	const bool bApplyVerbosityCap = FVisualLogger::IsUsingVerbosityFilterWhenRendering();
#else
	constexpr bool bApplyVerbosityCap = false;
#endif // UE_DEBUG_RENDERING_ENABLED
	if (const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName))
	{
		return State->bShouldRender && (!bApplyVerbosityCap || Verbosity <= State->GetRenderingMaxVerbosity());
	}
	return false;
}

