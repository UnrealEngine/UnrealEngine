// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Trace/TakesTraceConfig.h"
#include "Trace/Trace.h"

#if UE_TAKES_TRACE_ENABLED
	UE_TRACE_CHANNEL_EXTERN(TakeSourcesChannel, TAKESCORE_API);
#	define UE_SCOPED_TAKESOURCES_TRACE(TraceName) TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(TraceName, TakeSourcesChannel)
#else
#	define UE_SCOPED_TAKESOURCES_TRACE(TraceName)
#endif
