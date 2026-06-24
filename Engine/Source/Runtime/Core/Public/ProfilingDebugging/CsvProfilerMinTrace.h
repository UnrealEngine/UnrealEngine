// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "HAL/PreprocessorHelpers.h"
#include "Misc/Build.h"
#include "ProfilingDebugging/CsvProfilerConfig.h"
#include "Trace/Config.h"
#include "Trace/Trace.h"

// Whether to allow the CSV profiler minimal trace in shipping builds.
// Enable in a .Target.cs file if required.
#ifndef CSV_PROFILER_ENABLE_MINIMAL_TRACE_IN_SHIPPING
#define CSV_PROFILER_ENABLE_MINIMAL_TRACE_IN_SHIPPING 0
#endif

// The new tracing for CSV Profiler that could be enabled in the shipping builds.
#ifndef UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED
#define UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED (UE_TRACE_MINIMAL_ENABLED && CSV_PROFILER && (!UE_BUILD_SHIPPING || CSV_PROFILER_ENABLE_MINIMAL_TRACE_IN_SHIPPING))
#endif

class FName;

// The new minimal tracing for CSV Profiler.
#if UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED

UE_TRACE_MINIMAL_CHANNEL_CUSTOM_EXTERN(CsvChannel, FCsvChannel)

struct FCsvProfilerMinTrace
{
	CORE_API static void Initialize();
	CORE_API static void Shutdown();

	//CORE_API static void OnTraceStarted();
	//CORE_API static void OnTraceStopped();

	CORE_API static void StartRecording();
	CORE_API static void StopRecording();

	static void OutputBeginCapture(const TCHAR* Filename);
	static void OutputEndCapture();

	static void OutputMetadata(const TCHAR* Key, const TCHAR* Value);

	static void OutputBeginFrame(int32 FrameNumber);
	static void OutputEndFrame(int32 FrameNumber);
	static void OutputBeginFrameRT(int32 FrameNumberRT);
	static void OutputEndFrameRT(int32 FrameNumberRT);

	static void OutputRegisterCategory(int32 Index, const FString& CategoryName);

	static void OutputBeginScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName);
	static void OutputBeginScope(uint64 Cycles, int32 CategoryIndex, const FName& ScopeName);
	static void OutputEndScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName);
	static void OutputEndScope(uint64 Cycles, int32 CategoryIndex, const FName& ScopeName);

	static void OutputBeginExclusiveScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName);
	static void OutputEndExclusiveScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName);

	static void OutputCounter(uint64 Cycles, int32 CategoryIndex, const char* CounterName, uint8 OpType, int32 Value);
	static void OutputCounter(uint64 Cycles, int32 CategoryIndex, const FName& CounterName, uint8 OpType, int32 Value);
	static void OutputCounter(uint64 Cycles, int32 CategoryIndex, const char* CounterName, uint8 OpType, float Value);
	static void OutputCounter(uint64 Cycles, int32 CategoryIndex, const FName& CounterName, uint8 OpType, float Value);

	static void OutputEvent(uint64 Cycles, int32 CategoryIndex, const FString& EventText);

private:
	static bool bIsRecording;
	static bool bIsCapturing;
};

#define TRACE_MINIMAL_CSV_START_RECORDING() \
	FCsvProfilerMinTrace::StartRecording();

#define TRACE_MINIMAL_CSV_STOP_RECORDING() \
	FCsvProfilerMinTrace::StopRecording();

#define TRACE_MINIMAL_CSV_BEGIN_CAPTURE(Filename) \
	FCsvProfilerMinTrace::OutputBeginCapture(Filename);

#define TRACE_MINIMAL_CSV_END_CAPTURE() \
	FCsvProfilerMinTrace::OutputEndCapture();

#define TRACE_MINIMAL_CSV_METADATA(Key, Value) \
	FCsvProfilerMinTrace::OutputMetadata(Key, Value);

#define TRACE_MINIMAL_CSV_BEGIN_FRAME(FrameNumber) \
	FCsvProfilerMinTrace::OutputBeginFrame(FrameNumber);

#define TRACE_MINIMAL_CSV_END_FRAME(FrameNumber) \
	FCsvProfilerMinTrace::OutputEndFrame(FrameNumber);

#define TRACE_MINIMAL_CSV_BEGIN_FRAME_RT(FrameNumberRT) \
	FCsvProfilerMinTrace::OutputBeginFrameRT(FrameNumberRT);

#define TRACE_MINIMAL_CSV_END_FRAME_RT(FrameNumberRT) \
	FCsvProfilerMinTrace::OutputEndFrameRT(FrameNumberRT);

#define TRACE_MINIMAL_CSV_REGISTER_CATEGORY_STR(Index, CategoryName) \
	FCsvProfilerMinTrace::OutputRegisterCategory(Index, CategoryName);

#define TRACE_MINIMAL_CSV_BEGIN_SCOPE(Cycles, CategoryIndex, ScopeName) \
	FCsvProfilerMinTrace::OutputBeginScope(Cycles, CategoryIndex, ScopeName);

#define TRACE_MINIMAL_CSV_END_SCOPE(Cycles, CategoryIndex, ScopeName) \
	FCsvProfilerMinTrace::OutputEndScope(Cycles, CategoryIndex, ScopeName);

#define TRACE_MINIMAL_CSV_BEGIN_EXCLUSIVE_SCOPE(Cycles, CategoryIndex, ScopeName) \
	FCsvProfilerMinTrace::OutputBeginExclusiveScope(Cycles, CategoryIndex, ScopeName);

#define TRACE_MINIMAL_CSV_END_EXCLUSIVE_SCOPE(Cycles, CategoryIndex, ScopeName) \
	FCsvProfilerMinTrace::OutputEndExclusiveScope(Cycles, CategoryIndex, ScopeName);

#define TRACE_MINIMAL_CSV_COUNTER(Cycles, CategoryIndex, StatName, OpType, Value) \
	FCsvProfilerMinTrace::OutputCounter(Cycles, CategoryIndex, StatName, OpType, Value);

#define TRACE_MINIMAL_CSV_EVENT(Cycles, CategoryIndex, EventText) \
	FCsvProfilerMinTrace::OutputEvent(Cycles, CategoryIndex, EventText);

#else // UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED

#define TRACE_MINIMAL_CSV_START_RECORDING()
#define TRACE_MINIMAL_CSV_STOP_RECORDING()

#define TRACE_MINIMAL_CSV_BEGIN_CAPTURE(Filename)
#define TRACE_MINIMAL_CSV_END_CAPTURE()
#define TRACE_MINIMAL_CSV_METADATA(Key, Value)

#define TRACE_MINIMAL_CSV_BEGIN_FRAME(FrameNumber)
#define TRACE_MINIMAL_CSV_END_FRAME(FrameNumber)
#define TRACE_MINIMAL_CSV_BEGIN_FRAME_RT(FrameNumberRT)
#define TRACE_MINIMAL_CSV_END_FRAME_RT(FrameNumberRT)

#define TRACE_MINIMAL_CSV_REGISTER_CATEGORY_STR(Index, CategoryName)

#define TRACE_MINIMAL_CSV_BEGIN_SCOPE(Cycles, CategoryIndex, ScopeName)
#define TRACE_MINIMAL_CSV_END_SCOPE(Cycles, CategoryIndex, ScopeName)
#define TRACE_MINIMAL_CSV_BEGIN_EXCLUSIVE_SCOPE(Cycles, CategoryIndex, ScopeName)
#define TRACE_MINIMAL_CSV_END_EXCLUSIVE_SCOPE(Cycles, CategoryIndex, ScopeName)

#define TRACE_MINIMAL_CSV_COUNTER(Cycles, CategoryIndex, StatName, OpType, Value)
#define TRACE_MINIMAL_CSV_EVENT(Cycles, CategoryIndex, EventText)

#endif // UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED
