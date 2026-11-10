// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Trace/TakesTraceConfig.h"
#include "Trace/Trace.h"

#if UE_TAKES_TRACE_ENABLED
	UE_TRACE_CHANNEL_EXTERN(TakeTrackRecordersChannel, TAKETRACKRECORDERS_API);
#	define UE_SCOPED_TAKETRACKRECORDERS_TRACE(TraceName) TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(TraceName, TakeTrackRecordersChannel)
#else
#	define UE_SCOPED_TAKETRACKRECORDERS_TRACE(TraceName)
#endif
