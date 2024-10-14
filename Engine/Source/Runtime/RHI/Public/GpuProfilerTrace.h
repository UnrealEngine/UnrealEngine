// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Trace/Config.h"

#if !defined(GPUPROFILERTRACE_ENABLED)
#if UE_TRACE_ENABLED && !UE_BUILD_SHIPPING
// The trace implementation for the old GPU Profiler (FGpuProfilerTrace API) is deprecated in UE 5.6.
// The new GPU Profiler has a different trace implementation (see UE_TRACE_GPU_PROFILER_ENABLED and FGPUProfilerSink_Trace).
#define GPUPROFILERTRACE_ENABLED !RHI_NEW_GPU_PROFILER
#else
#define GPUPROFILERTRACE_ENABLED 0
#endif
#endif

#if GPUPROFILERTRACE_ENABLED

#if RHI_NEW_GPU_PROFILER
// Define this structure here when the new GPU profiler is enabled so we can still build the old trace API.
// @todo - remove this. GPU timestamp calibration is no longer necessary with the new GPU profiler, as the
// platform RHIs are expected to translate timestamps from GPU to CPU clock domain before they reach the profiler.
struct FGPUTimingCalibrationTimestamp
{
	uint64 GPUMicroseconds = 0;
	uint64 CPUMicroseconds = 0;
};
#endif

class FName;

#if RHI_NEW_GPU_PROFILER
// Adds a GPUIndex argument to each function in the API without breaking back compat
#define GPU_TRACE_ARG , uint32 GPUIndex
#else
#define GPU_TRACE_ARG
#endif

struct FGpuProfilerTrace
{
	RHI_API static void BeginFrame(struct FGPUTimingCalibrationTimestamp& Calibration GPU_TRACE_ARG);
	RHI_API static void SpecifyEventByName(const FName& Name GPU_TRACE_ARG);
	RHI_API static void BeginEventByName(const FName& Name, uint32 FrameNumber, uint64 TimestampMicroseconds GPU_TRACE_ARG);
	RHI_API static void EndEvent(uint64 TimestampMicroseconds GPU_TRACE_ARG);
	RHI_API static void EndFrame(uint32 GPUIndex);
	RHI_API static void Deinitialize();
};

#undef GPU_TRACE_ARG

#endif // GPUPROFILERTRACE_ENABLED

// Deprecated macros
#define TRACE_GPUPROFILER_DEFINE_EVENT_TYPE(...)         UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_DEFINE_EVENT_TYPE has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
#define TRACE_GPUPROFILER_DECLARE_EVENT_TYPE_EXTERN(...) UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_DECLARE_EVENT_TYPE_EXTERN has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
#define TRACE_GPUPROFILER_EVENT_TYPE(...)                UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_EVENT_TYPE has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.") nullptr
#define TRACE_GPUPROFILER_BEGIN_FRAME(...)               UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_BEGIN_FRAME has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
#define TRACE_GPUPROFILER_BEGIN_EVENT(...)               UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_BEGIN_EVENT has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
#define TRACE_GPUPROFILER_END_EVENT(...)                 UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_END_EVENT has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
#define TRACE_GPUPROFILER_END_FRAME(...)                 UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_END_FRAME has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
#define TRACE_GPUPROFILER_DEINITIALIZE(...)              UE_DEPRECATED_MACRO(5.6, "TRACE_GPUPROFILER_DEINITIALIZE has been deprecated and it is non functional. Use standard RHI breadcrumb events instead.")
