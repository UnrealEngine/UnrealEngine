// Copyright Epic Games, Inc. All Rights Reserved.

#include "VLogRenderingActor.h"
#include "Misc/CoreDelegates.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RewindDebuggerVLogSettings.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerUserSettings.h"
#include "VisualLoggerShaderPipeline.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VLogRenderingActor)

AVLogRenderingActor::AVLogRenderingActor(const FObjectInitializer& ObjectInitializer)
{
	if (HasAnyFlags(RF_ClassDefaultObject) == false)
	{
		UE::VisualLogger::ShaderPipeline::RegisterTimelineSource(*this);
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &AVLogRenderingActor::OnEndFrame);
	}
}

AVLogRenderingActor::~AVLogRenderingActor()
{
	if (HasAnyFlags(RF_ClassDefaultObject) == false)
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		UE::VisualLogger::ShaderPipeline::UnregisterTimelineSource(*this);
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

	// Non-destructive: Reset moved to OnEndFrame so every per-frame consumer (multi-viewport "VisLog" dispatches) walks the same snapshot.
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

