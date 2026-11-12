// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Trace/TakesTraceConfig.h"
#include "Trace/Trace.h"

#if UE_TAKES_TRACE_ENABLED
	UE_TRACE_CHANNEL_EXTERN(TakesCoreChannel, TAKESCORE_API);
#	define UE_SCOPED_TAKESCORE_TRACE(TraceName) TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(TraceName, TakesCoreChannel)
#	define UE_SCOPED_TAKESCORE_TRACE_TEXT(TraceName) TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_ON_CHANNEL(TraceName, TakesCoreChannel)
#else
#	define UE_SCOPED_TAKESCORE_TRACE(TraceName)
#	define UE_SCOPED_TAKESCORE_TRACE_TEXT(TraceName)
#endif
