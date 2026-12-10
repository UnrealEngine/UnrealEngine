// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
