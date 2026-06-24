// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProfilingDebugging/CsvProfilerMinTrace.h"

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Utf8String.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/StringsTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/Config.h"
#include "Trace/Detail/Channel.h"
#include "Trace/Trace.inl"
#include "UObject/NameTypes.h"

// The new minimal tracing for CSV Profiler.
#if UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED

// If FStringTrace::GetNameRef() can be used or not...
#define UE_CSV_PROFILER_TRACE_FNAME 0 //UE_TRACE_ENABLED

// Starts/stops CSV Profiler trace recording when the channel is enabled/disabled
class FCsvChannel : public UE::Trace::FChannel
{
	virtual void OnToggled(bool bNewState) override
	{
		if (bNewState)
		{
			FCsvProfilerMinTrace::StartRecording();
		}
		else
		{
			FCsvProfilerMinTrace::StopRecording();
		}
	}
};

UE_TRACE_MINIMAL_CHANNEL_CUSTOM_DEFINE(CsvChannel, FCsvChannel, "CSV Profiler Minimal Tracing", false)

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, BeginCapture, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Filename)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, EndCapture, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, Metadata, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Key)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Value)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, BeginFrame, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, FrameType)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, FrameNumber)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, EndFrame, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, FrameType)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, FrameNumber)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, RegisterCategory)//, NoSync | Important)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, Index)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Name)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, BeginScope, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name)
UE_TRACE_MINIMAL_EVENT_END()

#if UE_CSV_PROFILER_TRACE_FNAME
UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, BeginScopeFName, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::FEventRef32, NameRef)
UE_TRACE_MINIMAL_EVENT_END()
#endif

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, EndScope, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex) // debug
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name) // debug
UE_TRACE_MINIMAL_EVENT_END()

#if UE_CSV_PROFILER_TRACE_FNAME
UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, EndScopeFName, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex) // debug
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::FEventRef32, NameRef) // debug
UE_TRACE_MINIMAL_EVENT_END()
#endif

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, BeginExclusiveScope, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, EndExclusiveScope, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex) // debug
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name) // debug
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, CounterInt32)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, OpType)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, Value)
UE_TRACE_MINIMAL_EVENT_END()

#if UE_CSV_PROFILER_TRACE_FNAME
UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, CounterInt32FName)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::FEventRef32, NameRef)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, OpType)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, Value)
UE_TRACE_MINIMAL_EVENT_END()
#endif

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, CounterFloat)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, OpType)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, Value)
UE_TRACE_MINIMAL_EVENT_END()

#if UE_CSV_PROFILER_TRACE_FNAME
UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, CounterFloatFName)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::FEventRef32, NameRef)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, OpType)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, Value)
UE_TRACE_MINIMAL_EVENT_END()
#endif

UE_TRACE_MINIMAL_EVENT_BEGIN(CsvProfilerMin, Event)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, CategoryIndex)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Text)
UE_TRACE_MINIMAL_EVENT_END()

bool FCsvProfilerMinTrace::bIsRecording = false;
bool FCsvProfilerMinTrace::bIsCapturing = false;

static FAutoConsoleCommand CVarCsvStartTraceRecording(
	TEXT("csv.StartTraceRecording"),
	TEXT("Start trace recording for CSV Profiler (minimal tracing)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			// Drive recording through the channel.
			// FCsvChannel::OnToggled starts recording once the channel is enabled.
			CsvChannel.Toggle(true);
		})
);
static FAutoConsoleCommand CVarCsvStopTraceRecording(
	TEXT("csv.StopTraceRecording"),
	TEXT("Stop trace recording for CSV Profiler (minimal tracing)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			// FCsvChannel::OnToggled stops recording once the channel is disabled.
			CsvChannel.Toggle(false);
		})
);

void FCsvProfilerMinTrace::Initialize()
{
}

void FCsvProfilerMinTrace::Shutdown()
{
}

void FCsvProfilerMinTrace::StartRecording()
{
	UE_LOGF(LogCore, Log, "UE_TRACE_ENABLED=%d", UE_TRACE_ENABLED);
	UE_LOGF(LogCore, Log, "UE_TRACE_MINIMAL_ENABLED=%d", UE_TRACE_MINIMAL_ENABLED);
	UE_LOGF(LogCore, Log, "UE_TRACE_ENABLED_SHIPPING_EXPERIMENTAL=%d", UE_TRACE_ENABLED_SHIPPING_EXPERIMENTAL);
	UE_LOGF(LogCore, Log, "CSV_PROFILER_ENABLE_MINIMAL_TRACE_IN_SHIPPING=%d", CSV_PROFILER_ENABLE_MINIMAL_TRACE_IN_SHIPPING);

#if !defined(UE_TRACE_ALLOW_TCP_TRACING)
	UE_LOGF(LogCore, Log, "UE_TRACE_ALLOW_TCP_TRACING is not defined");
#else
	UE_LOGF(LogCore, Log, "UE_TRACE_ALLOW_TCP_TRACING=%d", UE_TRACE_ALLOW_TCP_TRACING);
#endif
#if !defined(UE_TRACE_ALLOW_IMPORTANT_EVENTS)
	UE_LOGF(LogCore, Log, "UE_TRACE_ALLOW_IMPORTANT_EVENTS is not defined");
#else
	UE_LOGF(LogCore, Log, "UE_TRACE_ALLOW_IMPORTANT_EVENTS=%d", UE_TRACE_ALLOW_IMPORTANT_EVENTS);
#endif

	if (bIsRecording)
	{
		UE_LOGF(LogCore, Warning, "FCsvProfilerMinTrace: StartRecording: Trace recording is already active!");
		return;
	}

#if 0 // DEBUG: Ensure trace is started (connected to UTS).
	if (!UE::Trace::IsTracing())
	{
		//FTraceAuxiliary::FOptions Options;
		//Options.bExcludeTail = true;
		//if (!FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::Network, TEXT("127.0.0.1"), TEXT("csv"), &Options, LogCore))

		UE::Trace::FInitializeDesc Desc;
		//Desc.TailSizeBytes = 0;
		UE::Trace::Initialize(Desc);
		UE::Trace::StartWorkerThread();
		if (!UE::Trace::SendTo(TEXT("127.0.0.1"), 0, UE::Trace::FSendFlags::ExcludeTail))
		{
			UE_LOGF(LogCore, Error, "FCsvProfilerMinTrace: Failed to start tracing!");
			return;
		}
	}
#endif

	if (UE::Trace::IsTracing())
	{
		UE::Trace::FStatistics Stats;
		UE::Trace::GetStatistics(Stats);
		UE_LOGF(LogCore, Log, "FCsvProfilerMinTrace: BytesSent=%llu, BytesTraced=%llu, MemoryUsed=%llu, CacheAllocated=%u, CacheUsed=%u, CacheWaste=%u",
			Stats.BytesSent, Stats.BytesTraced, Stats.MemoryUsed, Stats.CacheAllocated, Stats.CacheUsed, Stats.CacheWaste);
	}
	else
	{
		UE_LOGF(LogCore, Error, "FCsvProfilerMinTrace: NOT TRACING :(");
	}

	bIsRecording = true;

	FCsvProfiler* CsvProfiler = FCsvProfiler::Get();

	// Enumerate and trace the already registered categories.
	const int32 CategoryCount = CsvProfiler->GetCategoryCount();
	for (int32 CategoryIndex = 0; CategoryIndex < CategoryCount; ++CategoryIndex)
	{
		FString CategoryName = CsvProfiler->GetCategoryNameByIndex(CategoryIndex);
		OutputRegisterCategory(CategoryIndex, CategoryName);
	}

	FCsvProfiler::Get()->BeginCapture(-1);
}

void FCsvProfilerMinTrace::StopRecording()
{
	if (!bIsRecording)
	{
		UE_LOGF(LogCore, Log, "FCsvProfilerMinTrace: StopRecording: Trace recording is not active!");
		return;
	}
	bIsRecording = false;

	FCsvProfiler::Get()->EndCapture();
}

void FCsvProfilerMinTrace::OutputBeginCapture(const TCHAR* Filename)
{
	bIsCapturing = bool(CsvChannel);
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginCapture, CsvChannel)
		<< BeginCapture.Cycles(FPlatformTime::Cycles64())
		<< BeginCapture.Filename(Filename);
}

void FCsvProfilerMinTrace::OutputEndCapture()
{
	// If BeginCapture was emitted, we need to emit the EndCapture event
	// no matter if CsvChannel has been turned off already.
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndCapture, bIsCapturing)
		<< EndCapture.Cycles(FPlatformTime::Cycles64());
	bIsCapturing = false;
}

void FCsvProfilerMinTrace::OutputMetadata(const TCHAR* Key, const TCHAR* Value)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, Metadata, CsvChannel)
		<< Metadata.Key(Key)
		<< Metadata.Value(Value);
}

void FCsvProfilerMinTrace::OutputBeginFrame(int32 FrameNumber)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginFrame, CsvChannel)
		<< BeginFrame.Cycles(FPlatformTime::Cycles64())
		<< BeginFrame.FrameType(0) // game thread
		<< BeginFrame.FrameNumber(FrameNumber);
}

void FCsvProfilerMinTrace::OutputEndFrame(int32 FrameNumber)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndFrame, CsvChannel)
		<< EndFrame.Cycles(FPlatformTime::Cycles64())
		<< EndFrame.FrameType(0) // game thread
		<< EndFrame.FrameNumber(FrameNumber);
}

void FCsvProfilerMinTrace::OutputBeginFrameRT(int32 FrameNumberRT)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginFrame, CsvChannel)
		<< BeginFrame.Cycles(FPlatformTime::Cycles64())
		<< BeginFrame.FrameType(1) // render thread
		<< BeginFrame.FrameNumber(FrameNumberRT);
}

void FCsvProfilerMinTrace::OutputEndFrameRT(int32 FrameNumberRT)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndFrame, CsvChannel)
		<< EndFrame.Cycles(FPlatformTime::Cycles64())
		<< EndFrame.FrameType(1) // render thread
		<< EndFrame.FrameNumber(FrameNumberRT);
}

void FCsvProfilerMinTrace::OutputRegisterCategory(int32 Index, const FString& CategoryName)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, RegisterCategory, CsvChannel)//, CategoryName.Len() * sizeof(TCHAR))
		<< RegisterCategory.Index(Index)
		<< RegisterCategory.Name(*CategoryName, CategoryName.Len());
}

void FCsvProfilerMinTrace::OutputBeginScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginScope, CsvChannel)
		<< BeginScope.Cycles(Cycles)
		<< BeginScope.CategoryIndex(CategoryIndex)
		<< BeginScope.Name(ScopeName);
}

void FCsvProfilerMinTrace::OutputBeginScope(uint64 Cycles, int32 CategoryIndex, const FName& ScopeName)
{
	if (bool(CsvChannel))
	{
#if UE_CSV_PROFILER_TRACE_FNAME
		auto ScopeNameRef = FStringTrace::GetNameRef(ScopeName);
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginScopeFName, CsvChannel)
			<< BeginScopeFName.Cycles(Cycles)
			<< BeginScopeFName.CategoryIndex(CategoryIndex)
			<< BeginScopeFName.NameRef(ScopeNameRef);
#else
		FUtf8String ScopeNameUtf8 = ScopeName.ToUtf8String();
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginScope, CsvChannel)
			<< BeginScope.Cycles(Cycles)
			<< BeginScope.CategoryIndex(CategoryIndex)
			<< BeginScope.Name(reinterpret_cast<const ANSICHAR*>(*ScopeNameUtf8), int32(ScopeNameUtf8.NumBytesWithoutNull()));
#endif
	}
}

void FCsvProfilerMinTrace::OutputEndScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndScope, CsvChannel)
		<< EndScope.Cycles(Cycles)
		<< EndScope.CategoryIndex(CategoryIndex)
		<< EndScope.Name(ScopeName);
}

void FCsvProfilerMinTrace::OutputEndScope(uint64 Cycles, int32 CategoryIndex, const FName& ScopeName)
{
	if (bool(CsvChannel))
	{
#if UE_CSV_PROFILER_TRACE_FNAME
		auto ScopeNameRef = FStringTrace::GetNameRef(ScopeName);
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndScopeFName, CsvChannel)
			<< EndScopeFName.Cycles(Cycles)
			<< EndScopeFName.CategoryIndex(CategoryIndex)
			<< EndScopeFName.NameRef(ScopeNameRef);
#else
		FUtf8String ScopeNameUtf8 = ScopeName.ToUtf8String();
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndScope, CsvChannel)
			<< EndScope.Cycles(Cycles)
			<< EndScope.CategoryIndex(CategoryIndex)
			<< EndScope.Name(reinterpret_cast<const ANSICHAR*>(*ScopeNameUtf8), int32(ScopeNameUtf8.NumBytesWithoutNull()));
#endif
	}
}

void FCsvProfilerMinTrace::OutputBeginExclusiveScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, BeginExclusiveScope, CsvChannel)
		<< BeginExclusiveScope.Cycles(Cycles)
		<< BeginExclusiveScope.CategoryIndex(CategoryIndex)
		<< BeginExclusiveScope.Name(ScopeName);
}

void FCsvProfilerMinTrace::OutputEndExclusiveScope(uint64 Cycles, int32 CategoryIndex, const char* ScopeName)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, EndExclusiveScope, CsvChannel)
		<< EndExclusiveScope.Cycles(Cycles)
		<< EndExclusiveScope.CategoryIndex(CategoryIndex)
		<< EndExclusiveScope.Name(ScopeName);
}

void FCsvProfilerMinTrace::OutputCounter(uint64 Cycles, int32 CategoryIndex, const char* CounterName, uint8 OpType, int32 Value)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, CounterInt32, CsvChannel)
		<< CounterInt32.Cycles(Cycles)
		<< CounterInt32.CategoryIndex(CategoryIndex)
		<< CounterInt32.Name(CounterName)
		<< CounterInt32.OpType(OpType)
		<< CounterInt32.Value(Value);
}

void FCsvProfilerMinTrace::OutputCounter(uint64 Cycles, int32 CategoryIndex, const FName& CounterName, uint8 OpType, int32 Value)
{
	if (bool(CsvChannel))
	{
#if UE_CSV_PROFILER_TRACE_FNAME
		auto NameRef = FStringTrace::GetNameRef(CounterName);
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, CounterInt32FName, CsvChannel)
			<< CounterInt32FName.Cycles(Cycles)
			<< CounterInt32FName.CategoryIndex(CategoryIndex)
			<< CounterInt32FName.NameRef(NameRef)
			<< CounterInt32FName.OpType(OpType)
			<< CounterInt32FName.Value(Value);
#else
		FUtf8String CounterNameUtf8 = CounterName.ToUtf8String();
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, CounterInt32, CsvChannel)
			<< CounterInt32.Cycles(Cycles)
			<< CounterInt32.CategoryIndex(CategoryIndex)
			<< CounterInt32.Name(reinterpret_cast<const ANSICHAR*>(*CounterNameUtf8), int32(CounterNameUtf8.NumBytesWithoutNull()))
			<< CounterInt32.OpType(OpType)
			<< CounterInt32.Value(Value);
#endif
	}
}

void FCsvProfilerMinTrace::OutputCounter(uint64 Cycles, int32 CategoryIndex, const char* CounterName, uint8 OpType, float Value)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, CounterFloat, CsvChannel)
		<< CounterFloat.Cycles(Cycles)
		<< CounterFloat.CategoryIndex(CategoryIndex)
		<< CounterFloat.Name(CounterName)
		<< CounterFloat.OpType(OpType)
		<< CounterFloat.Value(Value);
}

void FCsvProfilerMinTrace::OutputCounter(uint64 Cycles, int32 CategoryIndex, const FName& CounterName, uint8 OpType, float Value)
{
	if (bool(CsvChannel))
	{
#if UE_CSV_PROFILER_TRACE_FNAME
		auto NameRef = FStringTrace::GetNameRef(CounterName);
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, CounterFloatFName, CsvChannel)
			<< CounterFloatFName.Cycles(Cycles)
			<< CounterFloatFName.CategoryIndex(CategoryIndex)
			<< CounterFloatFName.NameRef(NameRef)
			<< CounterFloatFName.OpType(OpType)
			<< CounterFloatFName.Value(Value);
#else
		FUtf8String CounterNameUtf8 = CounterName.ToUtf8String();
		UE_TRACE_MINIMAL_LOG(CsvProfilerMin, CounterFloat, CsvChannel)
			<< CounterFloat.Cycles(Cycles)
			<< CounterFloat.CategoryIndex(CategoryIndex)
			<< CounterFloat.Name(reinterpret_cast<const ANSICHAR*>(*CounterNameUtf8), int32(CounterNameUtf8.NumBytesWithoutNull()))
			<< CounterFloat.OpType(OpType)
			<< CounterFloat.Value(Value);
#endif
	}
}

void FCsvProfilerMinTrace::OutputEvent(uint64 Cycles, int32 CategoryIndex, const FString& EventText)
{
	UE_TRACE_MINIMAL_LOG(CsvProfilerMin, Event, CsvChannel)
		<< Event.Cycles(Cycles)
		<< Event.CategoryIndex(CategoryIndex)
		<< Event.Text(*EventText, EventText.Len());
}

#undef UE_CSV_PROFILER_TRACE_FNAME

#endif // UE_CSV_PROFILER_TRACE_MINIMAL_ENABLED
