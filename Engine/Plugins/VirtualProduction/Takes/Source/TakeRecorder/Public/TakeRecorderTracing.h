// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Trace/TakesTraceConfig.h"
#include "Trace/Trace.h"

#if UE_TAKES_TRACE_ENABLED
    UE_TRACE_CHANNEL_EXTERN(TakeRecorderChannel, TAKERECORDER_API);
#   define SCOPED_TAKERECORDER_TRACE(TraceName) TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(TraceName, TakeRecorderChannel)
#else
#	define SCOPED_TAKERECORDER_TRACE(TraceName)
#endif
