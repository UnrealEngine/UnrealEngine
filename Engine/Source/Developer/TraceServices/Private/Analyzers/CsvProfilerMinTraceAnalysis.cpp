// Copyright Epic Games, Inc. All Rights Reserved.

#include "CsvProfilerMinTraceAnalysis.h"

//#include "CborWriter.h"
#include "HAL/LowLevelMemTracker.h"
//#include "Serialization/MemoryWriter.h"

// TraceServices
#include "Common/Utils.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Threads.h"
#include "TraceServices/Model/TimingProfiler.h"

namespace TraceServices
{

////////////////////////////////////////////////////////////////////////////////////////////////////

FCsvProfilerMinTraceAnalyzer::FCsvProfilerMinTraceAnalyzer(IAnalysisSession& InSession, IEditableTimingProfilerProvider& InEditableTimingProfilerProvider, IEditableThreadProvider& InEditableThreadProvider)
	: Session(InSession)
	, EditableTimingProfilerProvider(InEditableTimingProfilerProvider)
	, EditableThreadProvider(InEditableThreadProvider)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FCsvProfilerMinTraceAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	auto& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_BeginCapture,        "CsvProfilerMin", "BeginCapture");
	Builder.RouteEvent(RouteId_EndCapture,          "CsvProfilerMin", "EndCapture");
	Builder.RouteEvent(RouteId_BeginFrame,          "CsvProfilerMin", "BeginFrame");
	Builder.RouteEvent(RouteId_EndFrame,            "CsvProfilerMin", "EndFrame");
	Builder.RouteEvent(RouteId_RegisterCategory,    "CsvProfilerMin", "RegisterCategory");
	Builder.RouteEvent(RouteId_CounterInt32,        "CsvProfilerMin", "CounterInt32");
	Builder.RouteEvent(RouteId_CounterInt32FName,   "CsvProfilerMin", "CounterInt32FName");
	Builder.RouteEvent(RouteId_CounterFloat,        "CsvProfilerMin", "CounterFloat");
	Builder.RouteEvent(RouteId_CounterFloatFName,   "CsvProfilerMin", "CounterFloatFName");
	Builder.RouteEvent(RouteId_Event,               "CsvProfilerMin", "Event");
	Builder.RouteEvent(RouteId_BeginScope,          "CsvProfilerMin", "BeginScope");
	Builder.RouteEvent(RouteId_BeginScopeFName,     "CsvProfilerMin", "BeginScopeFName");
	Builder.RouteEvent(RouteId_EndScope,            "CsvProfilerMin", "EndScope");
	Builder.RouteEvent(RouteId_EndScopeFName,       "CsvProfilerMin", "EndScopeFName");
	Builder.RouteEvent(RouteId_BeginExclusiveScope, "CsvProfilerMin", "BeginExclusiveScope");
	Builder.RouteEvent(RouteId_EndExclusiveScope,   "CsvProfilerMin", "EndExclusiveScope");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FCsvProfilerMinTraceAnalyzer::OnAnalysisEnd()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FCsvProfilerMinTraceAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FCsvProfilerMinTraceAnalyzer"));

	const auto& EventData = Context.EventData;

	switch (RouteId)
	{

	case RouteId_BeginCapture:
	{
		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);

		//TODO

		break;
	}

	case RouteId_EndCapture:
	{
		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);

		//TODO

		break;
	}

	case RouteId_BeginFrame:
	{
		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);
		int32 FrameType = EventData.GetValue<int32>("FrameType");
		int32 FrameNumber = EventData.GetValue<int32>("FrameNumber");

		//FAnalysisSessionEditScope _(Session);
		//TODO: FFrameProvider& FrameProvider;

		break;
	}

	case RouteId_EndFrame:
	{
		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);
		int32 FrameType = EventData.GetValue<int32>("FrameType");
		int32 FrameNumber = EventData.GetValue<int32>("FrameNumber");

		//FAnalysisSessionEditScope _(Session);
		//TODO: FFrameProvider& FrameProvider;

		break;
	}

	case RouteId_RegisterCategory:
	{
		const uint32 ThreadId = Context.ThreadInfo.GetId();

		int32 CategoryIndex = EventData.GetValue<int32>("Index");

		FString CategoryName;
		EventData.GetString("Name", CategoryName);

		UE_LOGF(LogTraceServices, Log, "[CSV] Tid=%u RegisterCategory Index=%d, Name=\"%ls\"", ThreadId, CategoryIndex, *CategoryName);

		FAnalysisSessionEditScope _(Session);
		const TCHAR* PersistentName = Session.StoreString(CategoryName);

		CategoriesMap.Add(CategoryIndex, PersistentName);
		break;
	}

	case RouteId_BeginScope:
	{
		const uint32 ThreadId = Context.ThreadInfo.GetId();

		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);
		int32 CategoryIndex = EventData.GetValue<int32>("Index");
		FString ScopeName;
		EventData.GetString("Name", ScopeName);

		UE_LOGF(LogTraceServices, VeryVerbose, "[CSV] Tid=%u BeginScope Time=%f, CategoryIndex=%d, Name=\"%ls\"", ThreadId, Time, CategoryIndex , *ScopeName);

		FThread& Thread = GetOrAddThread(ThreadId);
		const uint32 TimerId = GetOrAddTimerId(ScopeName);
		BeginScope(Thread, Time, TimerId);
		break;
	}

	case RouteId_EndScope:
	{
		const uint32 ThreadId = Context.ThreadInfo.GetId();

		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);
		int32 CategoryIndex = EventData.GetValue<int32>("Index");
		FString ScopeName;
		EventData.GetString("Name", ScopeName);

		UE_LOGF(LogTraceServices, VeryVerbose, "[CSV] Tid=%u EndScope Time=%f, CategoryIndex=%d, Name=\"%ls\"", ThreadId, Time, CategoryIndex, *ScopeName);

		FThread& Thread = GetOrAddThread(ThreadId);
		const uint32 TimerId = GetOrAddTimerId(ScopeName);
		EndScope(Thread, Time, TimerId);
		break;
	}

	case RouteId_BeginExclusiveScope:
	{
		const uint32 ThreadId = Context.ThreadInfo.GetId();

		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);
		int32 CategoryIndex = EventData.GetValue<int32>("Index");
		FString ScopeName;
		EventData.GetString("Name", ScopeName);

		UE_LOGF(LogTraceServices, VeryVerbose, "[CSV] Tid=%u BeginExclusiveScope Time=%f, CategoryIndex=%d, Name=\"%ls\"", ThreadId, Time, CategoryIndex, *ScopeName);
		//ScopeName += TEXT("_EX");

		FThread& Thread = GetOrAddThread(ThreadId);
		const uint32 TimerId = GetOrAddTimerId(ScopeName);
		BeginScope(Thread, Time, TimerId);
		break;
	}

	case RouteId_EndExclusiveScope:
	{
		const uint32 ThreadId = Context.ThreadInfo.GetId();

		const uint64 Cycles = EventData.GetValue<uint64>("Cycles");
		const double Time = Context.EventTime.AsSeconds(Cycles);
		int32 CategoryIndex = EventData.GetValue<int32>("Index");
		FString ScopeName;
		EventData.GetString("Name", ScopeName);

		UE_LOGF(LogTraceServices, VeryVerbose, "[CSV] Tid=%u EndExclusiveScope Time=%f, CategoryIndex=%d, Name=\"%ls\"", ThreadId, Time, CategoryIndex, *ScopeName);
		//ScopeName += TEXT("_EX");

		FThread& Thread = GetOrAddThread(ThreadId);
		const uint32 TimerId = GetOrAddTimerId(ScopeName);
		EndScope(Thread, Time, TimerId);
		break;
	}

	//////////////////////////////////////////////////

	} // switch (RouteId)

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

uint32 FCsvProfilerMinTraceAnalyzer::GetOrAddTimerId(const FString& Name)
{
	const uint32* FoundTimerId = TimerNameToIdMap.Find(Name);
	if (FoundTimerId)
	{
		return *FoundTimerId;
	}
	else
	{
		uint32 TimerId;
		{
			FAnalysisSessionEditScope _(Session);
			TimerId = EditableTimingProfilerProvider.AddCpuTimer(Name, nullptr, 0);
		}

		const TCHAR* TimerName = TEXT("<undefined>");
		{
			FAnalysisSessionReadScope _(Session);
			const ITimingProfilerProvider* TimingProfilerProvider = EditableTimingProfilerProvider.GetReadProvider();
			if (TimingProfilerProvider)
			{
				const ITimingProfilerTimerReader& TimerReader = TimingProfilerProvider->GetTimerReader();
				const FTimingProfilerTimer* Timer = TimerReader.GetTimer(TimerId);
				if (Timer)
				{
					TimerName = Timer->Name;
				}
			}
		}

		TimerNameToIdMap.Add(FString(Name), TimerId);
		TimerIdToNameMap.Add(TimerId, TimerName);
		return TimerId;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TCHAR* FCsvProfilerMinTraceAnalyzer::GetTimerName(uint32 TimerId) const
{
	const TCHAR* const* TimerNamePtr = TimerIdToNameMap.Find(TimerId);
	return TimerNamePtr ? *TimerNamePtr : TEXT("<unknown>");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FCsvProfilerMinTraceAnalyzer::FThread& FCsvProfilerMinTraceAnalyzer::GetOrAddThread(uint32 ThreadId)
{
	// It is not safe to merge the batched CPU Profiler events with CSV Profiler scope events.
	// A crash (check) may occur when events are added to the monotonic timeline!
	// Changing the thread id workarounds this crash --> events are added on a separate timeline (track),
	// but it will show in Insights in a track with "unknown" thread name.
	//ThreadId |= 0xF0000000;

	FThread* Thread = ThreadsMap.FindRef(ThreadId);
	if (!Thread)
	{
		Thread = new FThread();
		Thread->Id = ThreadId;
		//{
		//	FAnalysisSessionEditScope _(Session);
		//	Thread->Timeline = &EditableTimingProfilerProvider.GetCpuThreadEditableTimeline(ThreadId);
		//}
		ThreadsMap.Add(ThreadId, Thread);

		// Just in case the rest of Insight's reporting/analysis doesn't know about
		// this thread, we'll explicitly add it. For fault tolerance.
		FAnalysisSessionEditScope _(Session);
		if (ThreadId == 2)
		{
			const FString GameThreadName = FName(NAME_GameThread).GetPlainNameString();
			EditableThreadProvider.AddThread(ThreadId, *GameThreadName, EThreadPriority(-2));
			//EditableThreadProvider.SetThreadGroup(ThreadId, *GameThreadName);
		}
		else
		{
			EditableThreadProvider.AddThread(ThreadId, nullptr, TPri_Normal);
		}
	}
	return *Thread;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FCsvProfilerMinTraceAnalyzer::BeginScope(FThread& Thread, double BeginScopeTime, uint32 BeginScopeTimerId)
{
	Thread.ScopeStack.Push({ BeginScopeTime, BeginScopeTimerId });

	FAnalysisSessionEditScope _(Session);
	IEditableTimeline<FTimingProfilerEvent>& Timeline = EditableTimingProfilerProvider.GetCpuThreadEditableTimeline(Thread.Id);
	FTimingProfilerEvent Event;
	Event.TimerIndex = BeginScopeTimerId;
	const double LastTimestamp = Timeline.GetLastTimestamp();
	if (BeginScopeTime < LastTimestamp)
	{
		//BeginScopeTimerId = TimingProfilerProvider.GetOriginalTimerIdFromMetadata(BeginScopeTimerId);
		UE_LOGF(LogTraceServices, Error, "[CSV] Tid=%u BEGIN %u \"%ls\" : Time %f < %f !!!",
			Thread.Id,
			BeginScopeTimerId, GetTimerName(BeginScopeTimerId),
			BeginScopeTime, LastTimestamp);
		BeginScopeTime = LastTimestamp;
	}
	Timeline.AppendBeginEvent(BeginScopeTime, Event);
	Session.UpdateDurationSeconds(BeginScopeTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FCsvProfilerMinTraceAnalyzer::EndScope(FThread& Thread, double EndScopeTime, uint32 EndScopeTimerId)
{
	if (Thread.ScopeStack.IsEmpty())
	{
		UE_LOGF(LogTraceServices, Error, "[CSV] Tid=%u END %u \"%ls\" : Scope stack is empty!",
			Thread.Id,
			EndScopeTimerId, GetTimerName(EndScopeTimerId));
		return;
	}

	FOpenScope BeginScope = Thread.ScopeStack.Pop(EAllowShrinking::No);
	uint32 BeginScopeTimerId = BeginScope.TimerId;
	//{
	//	FAnalysisSessionReadScope _(Session);
	//	BeginScopeTimerId = TimingProfilerProvider.GetOriginalTimerIdFromMetadata(BeginScopeTimerId);
	//}
	if (BeginScopeTimerId != EndScopeTimerId)
	{
		UE_LOGF(LogTraceServices, Error, "[CSV] Tid=%u END %u \"%ls\" (%f) != BEGIN %u \"%ls\" (%f) !!!",
			Thread.Id,
			EndScopeTimerId, GetTimerName(EndScopeTimerId), EndScopeTime,
			BeginScopeTimerId, GetTimerName(BeginScopeTimerId), BeginScope.Time);
	}
	if (BeginScope.Time > EndScopeTime)
	{
		UE_LOGF(LogTraceServices, Error, "[CSV] Tid=%u END %u \"%ls\" (%f) < BEGIN %u \"%ls\" (%f) !!!",
			Thread.Id,
			EndScopeTimerId, GetTimerName(EndScopeTimerId), EndScopeTime,
			BeginScopeTimerId, GetTimerName(BeginScopeTimerId), BeginScope.Time);
	}

	FAnalysisSessionEditScope _(Session);
	IEditableTimeline<FTimingProfilerEvent>& Timeline = EditableTimingProfilerProvider.GetCpuThreadEditableTimeline(Thread.Id);
	const double LastTimestamp = Timeline.GetLastTimestamp();
	if (EndScopeTime < LastTimestamp)
	{
		UE_LOGF(LogTraceServices, Error, "[CSV] Tid=%u END %u \"%ls\" : Time %f < %f !!!",
			Thread.Id,
			EndScopeTimerId, GetTimerName(EndScopeTimerId),
			EndScopeTime, LastTimestamp);
		EndScopeTime = LastTimestamp;
	}
	Timeline.AppendEndEvent(EndScopeTime);
	Session.UpdateDurationSeconds(EndScopeTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace TraceServices
