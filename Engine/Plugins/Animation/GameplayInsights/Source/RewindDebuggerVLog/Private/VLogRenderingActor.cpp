// Copyright Epic Games, Inc. All Rights Reserved.

#include "VLogRenderingActor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RewindDebuggerVLogSettings.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerUserSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VLogRenderingActor)

AVLogRenderingActor::AVLogRenderingActor(const FObjectInitializer& ObjectInitializer)
{
}

AVLogRenderingActor::~AVLogRenderingActor()
{
}

void AVLogRenderingActor::Reset()
{
 	DebugShapes.Reset();
 	MarkComponentsRenderStateDirty();
}

void AVLogRenderingActor::AddLogEntry(const FVisualLogEntry& Entry)
{
	GetDebugShapes(Entry, false, DebugShapes);
 	MarkComponentsRenderStateDirty();
}

void AVLogRenderingActor::IterateDebugShapes(TFunction<void(const AVisualLoggerRenderingActorBase::FTimelineDebugShapes& Shapes)> Callback)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_RewindDebugger_IterateDebugShapes);

	Callback(DebugShapes);
 	DebugShapes.Reset();
}

bool AVLogRenderingActor::MatchCategoryFilters(const FName& CategoryName, ELogVerbosity::Type Verbosity) const
{
#if UE_DEBUG_RENDERING_ENABLED
	// See RewindDebuggerVLog.cpp::MatchCategoryFilters - the primary "Use display filters" atomic is the
	// process-wide kill-switch for the display side; bypass per-category state entirely when it is false.
	if (!FVisualLogger::IsUsingVerbosityFilterWhenRendering())
	{
		return true;
	}
#endif // UE_DEBUG_RENDERING_ENABLED
	if (const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName))
	{
		return State->bShouldRender && Verbosity <= State->GetRenderingMaxVerbosity();
	}
	return false;
}

