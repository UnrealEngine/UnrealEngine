// Copyright Epic Games, Inc. All Rights Reserved.

#include "TrimAnalyzer.h"

#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Templates/UniquePtr.h"

// TraceAnalysis
#include "Trace/Analysis.h"
#include "Trace/TraceWriter.h"

// TraceServices
#include "Common/Utils.h"
#include "TraceServices/TraceTrimmer.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

#define LogTraceTrimmerError(Format, ...) \
	{ \
		++NumErrors; \
		wprintf(L"Error: " Format "\n", ##__VA_ARGS__); \
		UE_LOG(LogTraceServices, Error, TEXT("[TraceTrimmer] " Format), ##__VA_ARGS__); \
	}
#define LogTraceTrimmerWarning(Format, ...) \
	{ \
		++NumWarnings; \
		wprintf(L"Warning: " Format "\n", ##__VA_ARGS__); \
		UE_LOG(LogTraceServices, Warning, TEXT("[TraceTrimmer] " Format), ##__VA_ARGS__); \
	}
#define LogTraceTrimmerMessage(Format, ...) \
	{ \
		wprintf(L"" Format "\n", ##__VA_ARGS__); \
		UE_LOG(LogTraceServices, Log, TEXT("[TraceTrimmer] " Format), ##__VA_ARGS__); \
	}

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace TraceServices
{

////////////////////////////////////////////////////////////////////////////////////////////////////

static uint32 GetThreadIdField(const UE::Trace::IAnalyzer::FOnEventContext& Context, const ANSICHAR* FieldName = "ThreadId")
{
	// Trace analysis was changed to be able to provide a suitable id. Prior to
	// this users of Trace would send along their own thread ids. For backwards
	// compatibility we'll bias field thread ids to avoid collision with Trace's.
	static const uint32 Bias = 0x70000000;
	uint32 ThreadId = Context.EventData.GetValue<uint32>(FieldName, 0);
	ThreadId |= ThreadId ? Bias : Context.ThreadInfo.GetId();
	return ThreadId;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTrimAnalyzer
////////////////////////////////////////////////////////////////////////////////////////////////////

FTrimAnalyzer::FTrimAnalyzer(FTrimParameters& InParameters, UE::Trace::FTraceWriter& InTraceWriter)
	: Parameters(InParameters)
	, TraceWriter(InTraceWriter)
{
	// Empty IncludeFilter is equivalent with "*.*" (include all).
	if (!Parameters.Include.IsEmpty() &&
		!Parameters.Include.Equals("*.*"))
	{
		InitNameFilter(Parameters.Include, IncludeFilter);
	}

	if (!Parameters.Exclude.IsEmpty())
	{
		InitNameFilter(Parameters.Exclude, ExcludeFilter);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FTrimAnalyzer::~FTrimAnalyzer()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::InitNameFilter(FAnsiString InFilter, FNameFilter& OutNameFilter)
{
	TArray<FAnsiString> FilterPatterns;
	InFilter.ParseIntoArray(FilterPatterns, ",", true);

	for (FAnsiString& Pattern : FilterPatterns)
	{
		TArray<FAnsiString> Names;
		Pattern.ParseIntoArray(Names, ".", true);

		if (Names.Num() == 2)
		{
			OutNameFilter.Patterns.Add({ Names[0], Names[1] });
		}
		else
		{
			LogTraceTrimmerWarning("Ignoring malformed event name pattern (%s) in filter (%s)!", ANSI_TO_TCHAR(*Pattern), ANSI_TO_TCHAR(*InFilter));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	LogTraceTrimmerMessage("Trimming...");

	AnalysisBeginTimestamp = FPlatformTime::Cycles64();

	Context.InterfaceBuilder.RouteAllEvents(0, false);
	Context.InterfaceBuilder.RouteAllEvents(1, true);

	KnownEvents[(int)EKnownEvent::Invalid].Id = InvalidEventId;
	KnownEvents[(int)EKnownEvent::Trace_NewEvent].Id = 0;
	for (uint32 EventId = 0; EventId <= MaxKnownEventId; ++EventId)
	{
		KnownEventMap[EventId] = EKnownEvent::Invalid;
	}
	KnownEventMap[0] = EKnownEvent::Trace_NewEvent;

	RegisterCallbacksForKnownEvents();

	TraceWriter.Begin(UE::Trace::ETraceWriterBeginOptions::DeclareDefaultEvents);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::OnAnalysisEnd()
{
	if (bIsTraceNewTraceEventDetected)
	{
		TraceWriter.End();
	}
	else
	{
		LogTraceTrimmerError("Invalid trace ($Trace.NewTrace not detected)!");
	}

	const uint64 AnalysisDuration = FPlatformTime::Cycles64() - AnalysisBeginTimestamp;
	const double Duration = double(AnalysisDuration) * FPlatformTime::GetSecondsPerCycle();
	FString AnalysisDurationString;
	if (Duration < 1.0)
	{
		AnalysisDurationString = FString::Printf(TEXT("%.06f seconds"), Duration);
	}
	else if (Duration < 60.0)
	{
		AnalysisDurationString = FString::Printf(TEXT("%.02f seconds"), Duration);
	}
	else if (Duration < 120.0)
	{
		AnalysisDurationString = FString::Printf(TEXT("%.02fs (1 minute %lli seconds)"), Duration, (int64)Duration % 60);
	}
	else
	{
		AnalysisDurationString = FString::Printf(TEXT("%.02fs (%lli minutes %lli seconds)"), Duration, (int64)Duration / 60, (int64)Duration % 60);
	}
	LogTraceTrimmerMessage("  done in %s", *AnalysisDurationString);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::OnVersion(uint32 InTransportVersion, uint32 InProtocolVersion)
{
	TransportVersion = InTransportVersion;
	ProtocolVersion = InProtocolVersion;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::RegisterCallbacksForKnownEvents()
{
	//////////////////////////////////////////////////
	// Misc.*

	KnownEvents[(int)EKnownEvent::Misc_RegionBeginWithId].Callback =
		[this](const FOnEventContext& Context)
		{
			const uint64 Cycle = Context.EventData.GetValue<uint64>("CycleAndId");
			UpdateThreadTime(Context, Cycle);
		};

	//////////////////////////////////////////////////
	// CpuProfiler.*

	KnownEvents[(int)EKnownEvent::CpuProfiler_EventBatchV3].Callback =
		[this](const FOnEventContext& Context)
		{
			const FEventData& EventData = Context.EventData;
			TArrayView<const uint8> Data = EventData.GetArrayView<uint8>("Data");
			if (Data.GetData() != nullptr)
			{
				ProcessCpuEventBatchV2V3(Context, Data.GetData(), Data.Num(), 3);
			}
		};

	KnownEvents[(int)EKnownEvent::CpuProfiler_EventBatchV2].Callback =
		[this](const FOnEventContext& Context)
		{
			const FEventData& EventData = Context.EventData;
			TArrayView<const uint8> Data = EventData.GetArrayView<uint8>("Data");
			if (Data.GetData() != nullptr)
			{
				ProcessCpuEventBatchV2V3(Context, Data.GetData(), Data.Num(), 2);
			}
		};

	KnownEvents[(int)EKnownEvent::CpuProfiler_EventBatch].Callback =
	KnownEvents[(int)EKnownEvent::CpuProfiler_EndCapture].Callback =
		[this](const FOnEventContext& Context)
		{
			const FEventData& EventData = Context.EventData;
			TArrayView<const uint8> Data = EventData.GetArrayView<uint8>("Data");
			if (Data.GetData() != nullptr)
			{
				ProcessCpuEventBatchV1(Context, Data.GetData(), Data.Num());
			}
		};

	//////////////////////////////////////////////////
	// GpuProfiler.*

	KnownEvents[(int)EKnownEvent::GpuProfiler_EventBeginBreadcrumb].Callback =
	KnownEvents[(int)EKnownEvent::GpuProfiler_EventBeginWork].Callback =
		[this](const FOnEventContext& Context)
		{
			const uint64 Cycle = Context.EventData.GetValue<uint64>("GPUTimestampTOP");
			UpdateThreadTime(Context, Cycle);
		};
	KnownEvents[(int)EKnownEvent::GpuProfiler_EventEndBreadcrumb].Callback =
	KnownEvents[(int)EKnownEvent::GpuProfiler_EventEndWork].Callback =
		[this](const FOnEventContext& Context)
		{
			const uint64 Cycle = Context.EventData.GetValue<uint64>("GPUTimestampBOP");
			UpdateThreadTime(Context, Cycle);
		};
	KnownEvents[(int)EKnownEvent::GpuProfiler_EventWait].Callback =
		[this](const FOnEventContext& Context)
		{
			const uint64 Cycle = Context.EventData.GetValue<uint64>("EndTime");
			UpdateThreadTime(Context, Cycle);
		};
	KnownEvents[(int)EKnownEvent::GpuProfiler_SignalFence].Callback =
	KnownEvents[(int)EKnownEvent::GpuProfiler_WaitFence].Callback =
		[this](const FOnEventContext& Context)
		{
			const uint64 Cycle = Context.EventData.GetValue<uint64>("CPUTimestamp");
			UpdateThreadTime(Context, Cycle);
		};

	//////////////////////////////////////////////////
	// Known events with a "Cycle" field

	KnownEvents[(int)EKnownEvent::Misc_Bookmark].Callback =
	KnownEvents[(int)EKnownEvent::Misc_ScreenshotHeader].Callback =
	KnownEvents[(int)EKnownEvent::Misc_RegionBegin].Callback =
	KnownEvents[(int)EKnownEvent::Misc_RegionEnd].Callback =
	KnownEvents[(int)EKnownEvent::Misc_RegionEndWithId].Callback =
	KnownEvents[(int)EKnownEvent::Misc_BeginFrame].Callback =
	KnownEvents[(int)EKnownEvent::Misc_EndFrame].Callback =
	KnownEvents[(int)EKnownEvent::Logging_LogMessage].Callback =
	KnownEvents[(int)EKnownEvent::PlatformFile_BeginOpen].Callback =
	KnownEvents[(int)EKnownEvent::PlatformFile_EndOpen].Callback =
	KnownEvents[(int)EKnownEvent::PlatformFile_BeginRead].Callback =
	KnownEvents[(int)EKnownEvent::PlatformFile_EndRead].Callback =
	KnownEvents[(int)EKnownEvent::PlatformFile_BeginClose].Callback =
	KnownEvents[(int)EKnownEvent::PlatformFile_EndClose].Callback =
	KnownEvents[(int)EKnownEvent::CpuProfiler_EndThread].Callback =
	KnownEvents[(int)EKnownEvent::Memory_Marker].Callback =
	KnownEvents[(int)EKnownEvent::LLM_TagValue].Callback =
	KnownEvents[(int)EKnownEvent::SlateTrace_AddWidget].Callback =
		[this](const FOnEventContext& Context)
		{
			const uint64 Cycle = Context.EventData.GetValue<uint64>("Cycle");
			UpdateThreadTime(Context, Cycle);
		};
}

///////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::ProcessKnownEvent(uint32 EventId, const ANSICHAR* LoggerName, const ANSICHAR* EventName)
{
	#define BEGIN_KNOWN_LOGGER(_Name) \
		if (FCStringAnsi::Strcmp(LoggerName, _Name) == 0) \
		{

	#define KNOWN_EVENT(_Name,_Id) \
			if (FCStringAnsi::Strcmp(EventName, _Name) == 0) \
			{ \
				KnownEvents[(int)EKnownEvent::_Id].Id = EventId; \
				KnownEventMap[EventId] = EKnownEvent::_Id; \
				break; \
			}

	#define END_KNOWN_LOGGER() \
			break; \
		}

	while (true)
	{
		BEGIN_KNOWN_LOGGER("$Trace")
			KNOWN_EVENT("NewEvent", Trace_NewEvent)
			//KNOWN_EVENT("NewTrace", Trace_NewTrace)
			//KNOWN_EVENT("ThreadTiming", Trace_ThreadTiming)
			//KNOWN_EVENT("ThreadInfo", Trace_ThreadInfo)
			//KNOWN_EVENT("ThreadGroupBegin", Trace_ThreadGroupBegin)
			//KNOWN_EVENT("ThreadGroupEnd", Trace_ThreadGroupEnd)
			//KNOWN_EVENT("ChannelAnnounce", Trace_ChannelAnnounce_Old) // deprecated
		END_KNOWN_LOGGER()

		//BEGIN_KNOWN_LOGGER("Trace")
			//KNOWN_EVENT("ChannelAnnounce", Trace_ChannelAnnounce)
			//KNOWN_EVENT("ChannelAnnounce", Trace_ChannelToggle)
		//END_KNOWN_LOGGER()

		//BEGIN_KNOWN_LOGGER("Diagnostics")
			//KNOWN_EVENT("Session", Diagnostics_Session) // deprecated
			//KNOWN_EVENT("Session2", Diagnostics_Session2)
		//END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("Misc")
			//KNOWN_EVENT("CreateThread", Misc_CreateThread)
			//KNOWN_EVENT("SetThreadGroup", Misc_SetThreadGroup)
			//KNOWN_EVENT("BeginThreadGroupScope", Misc_BeginThreadGroupScope)
			//KNOWN_EVENT("BookmarkSpec", Misc_BookmarkSpec)
			KNOWN_EVENT("Bookmark", Misc_Bookmark)
			KNOWN_EVENT("ScreenshotHeader", Misc_ScreenshotHeader)
			KNOWN_EVENT("RegionBegin", Misc_RegionBegin)
			KNOWN_EVENT("RegionBeginWithId", Misc_RegionBeginWithId)
			KNOWN_EVENT("RegionEnd", Misc_RegionEnd)
			KNOWN_EVENT("RegionEndWithId", Misc_RegionEndWithId)
			//KNOWN_EVENT("BeginGameFrame", Misc_BeginGameFrame)
			//KNOWN_EVENT("EndGameFrame", Misc_EndGameFrame)
			//KNOWN_EVENT("BeginRenderFrame", Misc_BeginRenderFrame)
			//KNOWN_EVENT("EndRenderFrame", Misc_EndRenderFrame)
			KNOWN_EVENT("BeginFrame", Misc_BeginFrame)
			KNOWN_EVENT("EndFrame", Misc_EndFrame)
		END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("Logging")
			//KNOWN_EVENT("LogCategory", Logging_LogCategory)
			//KNOWN_EVENT("LogMessageSpec", Logging_LogMessageSpec)
			KNOWN_EVENT("LogMessage", Logging_LogMessage)
		END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("PlatformFile")
			KNOWN_EVENT("BeginOpen", PlatformFile_BeginOpen)
			KNOWN_EVENT("EndOpen", PlatformFile_EndOpen)
			KNOWN_EVENT("BeginRead", PlatformFile_BeginRead)
			KNOWN_EVENT("EndRead", PlatformFile_EndRead)
			KNOWN_EVENT("BeginClose", PlatformFile_BeginClose)
			KNOWN_EVENT("EndClose", PlatformFile_EndClose)
		END_KNOWN_LOGGER()

		//BEGIN_KNOWN_LOGGER("LoadTime")
			//KNOWN_EVENT("ClassInfo", LoadTime_ClassInfo)
			//KNOWN_EVENT("NewAsyncPackage", LoadTime_NewAsyncPackage)
		//END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("GpuProfiler")
			//KNOWN_EVENT("EventSpec", GpuProfiler_EventSpec) // deprecated
			//KNOWN_EVENT("Frame", GpuProfiler_Frame) // deprecated
			//KNOWN_EVENT("Frame2", GpuProfiler_Frame2) // deprecated
			//KNOWN_EVENT("Init", GpuProfiler_Init)
			//KNOWN_EVENT("QueueSpec", GpuProfiler_QueueSpec)
			//KNOWN_EVENT("EventFrameBoundary", GpuProfiler_EventFrameBoundary)
			//KNOWN_EVENT("EventBreadcrumbSpec", GpuProfiler_EventBreadcrumbSpec)
			KNOWN_EVENT("EventBeginBreadcrumb", GpuProfiler_EventBeginBreadcrumb)
			KNOWN_EVENT("EventEndBreadcrumb", GpuProfiler_EventEndBreadcrumb)
			KNOWN_EVENT("EventBeginWork", GpuProfiler_EventBeginWork)
			KNOWN_EVENT("EventEndWork", GpuProfiler_EventEndWork)
			KNOWN_EVENT("EventWait", GpuProfiler_EventWait)
			//KNOWN_EVENT("EventStats", GpuProfiler_EventStats)
			KNOWN_EVENT("SignalFence", GpuProfiler_SignalFence)
			KNOWN_EVENT("WaitFence", GpuProfiler_WaitFence)
		END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("CpuProfiler")
			//KNOWN_EVENT("EventSpec", CpuProfiler_EventSpec)
			//KNOWN_EVENT("MetadataSpec", CpuProfiler_MetadataSpec)
			KNOWN_EVENT("Metadata", CpuProfiler_Metadata)
			KNOWN_EVENT("EventBatchV3", CpuProfiler_EventBatchV3)
			KNOWN_EVENT("EventBatchV2", CpuProfiler_EventBatchV2) // deprecated
			KNOWN_EVENT("EventBatch", CpuProfiler_EventBatch) // deprecated
			KNOWN_EVENT("EndCapture", CpuProfiler_EndCapture) // deprecated
			KNOWN_EVENT("EndThread", CpuProfiler_EndThread)
		END_KNOWN_LOGGER()

		//BEGIN_KNOWN_LOGGER("Stats")
			//KNOWN_EVENT("Spec", Stats_Spec)
		//END_KNOWN_LOGGER()

		//BEGIN_KNOWN_LOGGER("Counters")
			//KNOWN_EVENT("Spec", Counters_Spec)
		//END_KNOWN_LOGGER()

		//BEGIN_KNOWN_LOGGER("CsvProfiler")
			//KNOWN_EVENT("RegisterCategory", CsvProfiler_RegisterCategory)
			//KNOWN_EVENT("DefineInlineStat", CsvProfiler_DefineInlineStat)
			//KNOWN_EVENT("DefineDeclaredStat", CsvProfiler_DefineDeclaredStat)
			//KNOWN_EVENT("Metadata", CsvProfiler_Metadata)
			//KNOWN_EVENT("BeginCapture", CsvProfiler_BeginCapture)
		//END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("Memory")
			KNOWN_EVENT("Marker", Memory_Marker)
		END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("LLM")
			KNOWN_EVENT("TagValue", LLM_TagValue)
			//KNOWN_EVENT("TagsSpec", LLM_TagsSpec)
			//KNOWN_EVENT("TrackerSpec", LLM_TrackerSpec)
		END_KNOWN_LOGGER()

		BEGIN_KNOWN_LOGGER("SlateTrace")
			KNOWN_EVENT("AddWidget", SlateTrace_AddWidget)
		END_KNOWN_LOGGER()

		break;
	}

	#undef BEGIN_KNOWN_LOGGER
	#undef KNOWN_EVENT
	#undef END_KNOWN_LOGGER
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FTrimAnalyzer::FilterByEventName(const ANSICHAR* LoggerName, const ANSICHAR* EventName)
{
	// Include only the specified loggers and events.
	if (!IncludeFilter.IsEmpty())
	{
		bool bIsIncluded = false;

		FAnsiString LoggerNameStr(LoggerName);
		FAnsiString EventNameStr(EventName);

		for (const FNameFilterPattern& FilterPattern : IncludeFilter.Patterns)
		{
			if (LoggerNameStr.MatchesWildcard(FilterPattern.LoggerName) &&
				EventNameStr.MatchesWildcard(FilterPattern.EventName))
			{
				bIsIncluded = true;
				break;
			}
		}

		if (!bIsIncluded)
		{
			return false;
		}
	}

	// Exclude the specified loggers and events.
	if (!ExcludeFilter.IsEmpty())
	{
		bool bIsExcluded = false;

		FAnsiString LoggerNameStr(LoggerName);
		FAnsiString EventNameStr(EventName);

		for (const FNameFilterPattern& FilterPattern : ExcludeFilter.Patterns)
		{
			if (LoggerNameStr.MatchesWildcard(FilterPattern.LoggerName) &&
				EventNameStr.MatchesWildcard(FilterPattern.EventName))
			{
				bIsExcluded = true;
				break;
			}
		}

		if (bIsExcluded)
		{
			return false;
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FTrimAnalyzer::OnNewEvent(uint16 RouteId, const FEventTypeInfo& TypeInfo)
{
	const uint32 EventId = TypeInfo.GetId();

	const ANSICHAR* LoggerName = TypeInfo.GetLoggerName();
	check(LoggerName != nullptr);

	const ANSICHAR* EventName = TypeInfo.GetName();
	check(EventName != nullptr);

	//////////////////////////////////////////////////

	FEventInfo* EventInfo = EventInfos.Find(EventId);

	// Events are not expected to be declared multiple times.
	if (EventInfo)
	{
		if (EventInfo->TypeInfo->GetId() != EventId)
		{
			LogTraceTrimmerWarning("Event (%s.%s) with id %u is already declared with id %u!",
				ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName), EventId, EventInfo->TypeInfo->GetId());

			EventInfo = nullptr;
		}
		else
		{
			LogTraceTrimmerWarning("Event (%s.%s) is already declared!", ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName));
			return true;
		}
	}

	// Register the new event.
	check(!EventInfo);
	EventInfo = &EventInfos.Add(EventId, { &TypeInfo, InvalidWriterEventId, false });

	const UE::Trace::FTraceWriterEventInfo* WriterEventInfo = TraceWriter.FindEvent(LoggerName, EventName);
	if (WriterEventInfo)
	{
		// The event was already declared by trace writer.
		EventInfo->WriterEventId = WriterEventInfo->GetId();
	}

	// Pre-filter event by name.
	check(EventInfo);
	EventInfo->bIsFilteredOut = !FilterByEventName(LoggerName, EventName);

	//////////////////////////////////////////////////

	ProcessKnownEvent(EventId, LoggerName, EventName);

	//////////////////////////////////////////////////
	// Known $Trace.* events

	static constexpr FAnsiStringView TraceLoggerName = "$Trace";
	static constexpr FAnsiStringView TraceNewTraceEventName = "NewTrace";
	static constexpr FAnsiStringView TraceThreadInfoEventName = "ThreadInfo";

	// Is it a $Trace.* event?
	if (TraceLoggerName.Equals(LoggerName))
	{
		if (TraceNewTraceEventName.Equals(EventName))
		{
			// $Trace.NewTrace
			TraceNewTraceEventId = EventId;
		}
		else if (TraceThreadInfoEventName.Equals(EventName))
		{
			// $Trace.ThreadInfo
			TraceThreadInfoEventId = EventId;
		}

		// $Trace.* events are expected to be declared automatically (by TraceWriter.Begin() or by TraceWriter.DeclareDefaultEvents()).
		if (!WriterEventInfo)
		{
			LogTraceTrimmerWarning("Unknown default event (%s.%s)!", ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName));
		}
	}

	//////////////////////////////////////////////////
	// Filtering

	if (EventInfo->bIsFilteredOut)
	{
		// The event is filtered out by name.
		return true;
	}

	//////////////////////////////////////////////////
	// Declare event.

	if (WriterEventInfo)
	{
		LogTraceTrimmerMessage("Event %u (%s.%s) was already declared (writer id %u).", EventId, ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName), WriterEventInfo->GetId());
	}
	else
	{
		const UE::Trace::ETraceWriterEventFlags WriterEventFlags = UE::Trace::FTraceWriter::ConvertEventFlags(TypeInfo.GetFlags());
		auto& Builder = TraceWriter.DeclareEvent(LoggerName, EventName, WriterEventFlags);
		for (int FieldIndex = 0, FieldCount = TypeInfo.GetFieldCount(); FieldIndex < FieldCount; ++FieldIndex)
		{
			const FEventFieldInfo& FieldInfo = *(TypeInfo.GetFieldInfo(FieldIndex));
			UE::Trace::ETraceWriterFieldType WriterFieldType = UE::Trace::FTraceWriter::ConvertFieldType(FieldInfo);
			if (!EnumHasAnyFlags(WriterFieldType, UE::Trace::ETraceWriterFieldType::ReferenceFlag | UE::Trace::ETraceWriterFieldType::DefinitionIdFlag))
			{
				// Normal field
				Builder.Field(FieldInfo.GetName(), WriterFieldType);
			}
			else if (EnumHasAnyFlags(WriterFieldType, UE::Trace::ETraceWriterFieldType::ReferenceFlag))
			{
				// Reference field
				const uint32 RefUid = FieldInfo.GetRefUid();
				FEventInfo* RefEventInfo = EventInfos.Find(RefUid);
				uint16 WriterRefUid;
				if (RefEventInfo && RefEventInfo->WriterEventId != InvalidEventId)
				{
					WriterRefUid = uint16(RefEventInfo->WriterEventId);
				}
				else
				{
					WriterRefUid = 0;
					LogTraceTrimmerWarning("Invalid RefUid (%u) for event (%s.%s) field \"%s\"!",
						RefUid, ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName), ANSI_TO_TCHAR(FieldInfo.GetName()));
				}
				Builder.ReferenceField(FieldInfo.GetName(), WriterFieldType, WriterRefUid);
			}
			else // if (EnumHasAnyFlags(WriterFieldType, UE::Trace::ETraceWriterFieldType::DefinitionIdFlag))
			{
				// DefinitionId field
				Builder.DefinitionIdField(WriterFieldType);
			}
		}
		EventInfo->WriterEventId = Builder.End();
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FTrimAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	const FEventData& EventData = Context.EventData;

	const uint32 CurrentThreadId = Context.ThreadInfo.GetId();
	FTrimAnalyzer::FThreadInfo& CurrentThread = GetOrAddThread(CurrentThreadId);

	const FEventTypeInfo& TypeInfo = EventData.GetTypeInfo();

	const uint32 EventId = TypeInfo.GetId();
	check(EventId != InvalidEventId);

	const ANSICHAR* LoggerName = TypeInfo.GetLoggerName();
	check(LoggerName != nullptr);

	const ANSICHAR* EventName = TypeInfo.GetName();
	check(EventName != nullptr);

	//////////////////////////////////////////////////

	bool bShouldWriteEvent = true;

	FEventInfo* EventInfo = EventInfos.Find(EventId);
	if (!EventInfo)
	{
		if (LoggerName[0] == 0) // empty dispatch, expected on LeaveScope events
		{
			EventInfo = &EmptyEventInfo;
		}
		else
		{
			LogTraceTrimmerWarning("Event %u (%s.%s) is not registered!", EventId, ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName));
			const bool bIsFilteredOut = !FilterByEventName(LoggerName, EventName);
			EventInfo = &EventInfos.Add(EventId, { &TypeInfo, InvalidWriterEventId, bIsFilteredOut });
			bShouldWriteEvent = false;
		}
	}
	check(EventInfo);

	//////////////////////////////////////////////////
	// Processing known events

	check(EventId <= MaxKnownEventId);
	EKnownEvent KnownEvent = KnownEventMap[EventId];
	check((int)KnownEvent < (int)EKnownEvent::Count);
	const FKnownEvent& Event = KnownEvents[(int)KnownEvent];

	if (Event.Callback)
	{
		Event.Callback(Context);
	}

	//////////////////////////////////////////////////
	// Known $Trace.* events

	// $Trace.NewTrace
	if (EventId == TraceNewTraceEventId)
	{
		// $Trace.NewTrace should be encountered only once
		check(bIsTraceNewTraceEventDetected == false);
		bIsTraceNewTraceEventDetected = true;

		SessionCycleFrequency = Context.EventData.GetValue<uint64>("CycleFrequency");
		SessionStartCycle = Context.EventData.GetValue<uint64>("StartCycle");
		SessionStartTimeSinceEpoch = Context.EventData.GetValue<double>("StartDateTime");

		SessionCurrentCycle = SessionStartCycle;
		SessionCurrentTime = 0.0;

		auto TimeGetter = [this]() { return SessionCurrentCycle; };
		TraceWriter.SetCustomClock(SessionCycleFrequency, TimeGetter, SessionStartCycle, SessionStartTimeSinceEpoch);
		TraceWriter.WriteNewTraceEvent();
		bShouldWriteEvent = false;
	}
	else
	{
		// $Trace.NewTrace should be declared and emitted before any other event
		check(bIsTraceNewTraceEventDetected == true);
	}

	// $Trace.ThreadInfo
	if (EventId == TraceThreadInfoEventId)
	{
		uint32 ThreadId = Context.EventData.GetValue<uint32>("ThreadId");
		uint32 SystemId = Context.EventData.GetValue<uint32>("SystemId");
		int32 SortHint = Context.EventData.GetValue<int32>("SortHint");
		FAnsiStringView ThreadName;
		Context.EventData.GetString("Name", ThreadName);

		const UE::Trace::FTraceWriterThreadInfo* ThreadInfo = TraceWriter.GetThreadInfo(ThreadId);
		if (ThreadInfo != nullptr)
		{
			if (!ThreadName.Equals(ThreadInfo->GetName(), ESearchCase::CaseSensitive) ||
				SystemId != ThreadInfo->GetSystemId() ||
				SortHint != ThreadInfo->GetSortHint())
			{
				LogTraceTrimmerWarning("Thread %u is already registered with different properties (previous Name=\"%s\", SystemId=%u, SortHint=%d; new Name=\"%s\", SystemId=%u, SortHint=%d)!",
					ThreadId,
					*FString(ThreadInfo->GetName()), ThreadInfo->GetSystemId(), ThreadInfo->GetSortHint(),
					*FString(ThreadName), SystemId, SortHint);
			}
			else
			{
				LogTraceTrimmerMessage("Thread %u is already registered (Name=\"%s\", SystemId=%u, SortHint=%d).",
					ThreadId,
					*FString(ThreadName), SystemId, SortHint);
			}
			//bShouldWriteEvent = false;
		}
		else
		{
			LogTraceTrimmerMessage("Registering thread %u (Name=\"%s\", SystemId=%u, SortHint=%d).",
				ThreadId,
				*FString(ThreadName), SystemId, SortHint);

			constexpr bool bShouldWriteThreadInfo = false;
			TraceWriter.RegisterCustomThread(ThreadId, ThreadName, SystemId, SortHint, bShouldWriteThreadInfo);
			//TraceWriter.WriteThreadInfo(ThreadId);
			//bShouldWriteEvent = false;
		}
	}

	//////////////////////////////////////////////////
	// Filters

	if (EventInfo->bIsFilteredOut)
	{
		// Event is filtered out by name.
		bShouldWriteEvent = false;
	}

	if (bShouldWriteEvent &&
		CurrentThreadId != 1 &&
		(CurrentThread.CurrentTime < Parameters.StartTime ||
		 CurrentThread.CurrentTime > Parameters.EndTime))
	{
		// Non-important event is filtered out by time range.
		bShouldWriteEvent = false;
	}

	if (bShouldWriteEvent)
	{
		if (EventInfo->WriterEventId == InvalidWriterEventId)
		{
			LogTraceTrimmerWarning("Event %u (%s.%s) is not declared!", EventId, ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName));
			bShouldWriteEvent = false;
		}
	}

	//////////////////////////////////////////////////

	if (RouteId == 0) // Normal events
	{
		if (Style != EStyle::Normal)
		{
			LogTraceTrimmerWarning("Event (%s.%s) is dispatched as normal event, but with Style=%u!",
				ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName), (uint32)Style);
		}
	}
	else if (RouteId == 1) // Scoped events
	{
		if (Style == EStyle::EnterScope)
		{
			if (bShouldWriteEvent)
			{
				SetCurrentThread(CurrentThreadId);

				uint64 Timestamp = Context.EventTime.GetTimestamp();
				if (Timestamp != 0)
				{
					TraceWriter.WriteStampedEnterScopeEvent(SessionStartCycle + Timestamp);
				}
				else
				{
					TraceWriter.WriteEnterScopeEvent();
				}
			}
		}
		else if (Style == EStyle::LeaveScope)
		{
			if (bShouldWriteEvent)
			{
				SetCurrentThread(CurrentThreadId);

				uint64 Timestamp = Context.EventTime.GetTimestamp();
				if (Timestamp != 0)
				{
					TraceWriter.WriteStampedLeaveScopeEvent(SessionStartCycle + Timestamp);
				}
				else
				{
					TraceWriter.WriteLeaveScopeEvent();
				}

				bShouldWriteEvent = false;
			}
		}
		else // unknown Style
		{
			LogTraceTrimmerWarning("Event (%s.%s) is dispatched as scoped event, but with Style=%u!",
				ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName), (uint32)Style);
		}
	}
	else // unknown RouteId
	{
		LogTraceTrimmerWarning("Event (%s.%s) is dispatched on unknown route %u!",
			ANSI_TO_TCHAR(LoggerName), ANSI_TO_TCHAR(EventName), (uint32)RouteId);
	}

	//////////////////////////////////////////////////
	// Write event

	if (bShouldWriteEvent)
	{
		SetCurrentThread(CurrentThreadId);

		check(EventInfo);
		check(EventInfo->WriterEventId != InvalidWriterEventId);
		UE::Trace::FTraceWriterEventBuilder& EventBuilder = TraceWriter.WriteEvent(EventInfo->WriterEventId);

		const uint32 FieldCount = TypeInfo.GetFieldCount();
		for (uint32 FieldIndex = 0; FieldIndex < FieldCount; ++FieldIndex)
		{
			const FEventFieldInfo& FieldInfo = *(TypeInfo.GetFieldInfo(FieldIndex));
			if (FieldInfo.IsArray())
			{
				WriteArrayField(FieldIndex, FieldInfo, EventData, EventBuilder);
			}
			else
			{
				WriteScalarField(FieldIndex, FieldInfo, EventData, EventBuilder);

				// Detect timestamp fields...
				if (FieldInfo.GetType() == FEventFieldInfo::EType::Integer &&
					!FieldInfo.IsSigned() &&
					FieldInfo.GetTypeSize() == 8 &&
					FCStringAnsi::Strcmp(FieldInfo.GetName(), "Cycle") == 0)
				{
					const uint64 Cycle = EventData.GetValue<uint64>(FieldInfo.GetName());
					UpdateThreadTime(CurrentThread, Context, Cycle);
				}
			}
		}

		EventBuilder.End();
	}

	//////////////////////////////////////////////////

	bool bShouldStopAnalysis = false;

	// When we encounter a Sync event...
	if (TypeInfo.IsSync())
	{
		double ThreadMinTime = CurrentThread.CurrentTime;

		// ...we can sync times between threads.
		for (auto& KV : ThreadMap)
		{
			FThreadInfo& Thread = KV.Value;

			// Threads with old timestamps can be updated with time of the CurrentThread.
			if (Thread.CurrentCycle < CurrentThread.CurrentCycle)
			{
				Thread.CurrentCycle = CurrentThread.CurrentCycle;
				Thread.CurrentTime = CurrentThread.CurrentTime;
			}

			// Compute also the min timestamp of all threads.
			if (Thread.CurrentTime < ThreadMinTime)
			{
				ThreadMinTime = Thread.CurrentTime;
			}
		}

		// If all threads have timestamps past the EndTime limit we can stop analysis.
		if (ThreadMinTime > Parameters.EndTime)
		{
			bShouldStopAnalysis = true;
		}
	}

	return !bShouldStopAnalysis;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::WriteArrayField(
	uint32 FieldIndex,
	const UE::Trace::IAnalyzer::FEventFieldInfo& FieldInfo,
	const UE::Trace::IAnalyzer::FEventData& EventData,
	UE::Trace::FTraceWriterEventBuilder& EventBuilder)
{
	switch (FieldInfo.GetType())
	{
		case FEventFieldInfo::EType::Integer:
		{
			if (FieldInfo.IsSigned())
			{
				switch (FieldInfo.GetTypeSize())
				{
					case 1: // int8
					{
						const TArrayReader<int8>& Reader = EventData.GetArray<int8>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<int8>(Reader.GetData(), Reader.Num()));
						break;
					}
					case 2: // int16
					{
						const TArrayReader<int16>& Reader = EventData.GetArray<int16>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<int16>(Reader.GetData(), Reader.Num()));
						break;
					}
					case 4: // int32
					{
						const TArrayReader<int32>& Reader = EventData.GetArray<int32>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<int32>(Reader.GetData(), Reader.Num()));
						break;
					}
					case 8: // int64
					{
						const TArrayReader<int64>& Reader = EventData.GetArray<int64>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<int64>(Reader.GetData(), Reader.Num()));
						break;
					}
					default:
					{
						// error
						LogTraceTrimmerWarning("Invalid array field type: unsupported signed integer size (%u)!", uint32(FieldInfo.GetTypeSize()));
					}
				} // switch (FieldInfo.GetTypeSize())
			}
			else // unsigned
			{
				switch (FieldInfo.GetTypeSize())
				{
					case 1: // uint8
					{
						const TArrayReader<uint8>& Reader = EventData.GetArray<uint8>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<uint8>(Reader.GetData(), Reader.Num()));
						break;
					}
					case 2: // uint16
					{
						const TArrayReader<uint16>& Reader = EventData.GetArray<uint16>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<uint16>(Reader.GetData(), Reader.Num()));
						break;
					}
					case 4: // uint32
					{
						const TArrayReader<uint32>& Reader = EventData.GetArray<uint32>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<uint32>(Reader.GetData(), Reader.Num()));
						break;
					}
					case 8: // uint64
					{
						const TArrayReader<uint64>& Reader = EventData.GetArray<uint64>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, TConstArrayView<uint64>(Reader.GetData(), Reader.Num()));
						break;
					}
					default:
					{
						// error
						LogTraceTrimmerWarning("Invalid array field type: unsupported unsigned integer size (%u)!", uint32(FieldInfo.GetTypeSize()));
					}
				} // switch (FieldInfo.GetTypeSize())
			}
			break;
		}

		case FEventFieldInfo::EType::Float: // Float32 or Float64
		{
			switch (FieldInfo.GetTypeSize())
			{
				case 4: // float
				{
					const TArrayReader<float>& Reader = EventData.GetArray<float>(FieldInfo.GetName());
					EventBuilder.Field(FieldIndex, TConstArrayView<float>(Reader.GetData(), Reader.Num()));
					break;
				}
				case 8: // double
				{
					const TArrayReader<double>& Reader = EventData.GetArray<double>(FieldInfo.GetName());
					EventBuilder.Field(FieldIndex, TConstArrayView<double>(Reader.GetData(), Reader.Num()));
					break;
				}
				default:
				{
					// error
					LogTraceTrimmerWarning("Invalid array field type: unsupported float size (%u)!", uint32(FieldInfo.GetTypeSize()));
				}
			} // switch (FieldInfo.GetTypeSize())
			break;
		}

		case FEventFieldInfo::EType::AnsiString:
		{
			FAnsiStringView Value;
			EventData.GetString(FieldInfo.GetName(), Value);
			EventBuilder.Field(FieldIndex, Value);
			break;
		}

		case FEventFieldInfo::EType::WideString:
		{
			FWideStringView Value;
			EventData.GetString(FieldInfo.GetName(), Value);
			EventBuilder.Field(FieldIndex, Value);
			break;
		}

		default:
		{
			// error
			LogTraceTrimmerWarning("Invalid array field type (%u)!", uint32(FieldInfo.GetType()));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::WriteScalarField(
	uint32 FieldIndex,
	const UE::Trace::IAnalyzer::FEventFieldInfo& FieldInfo,
	const UE::Trace::IAnalyzer::FEventData& EventData,
	UE::Trace::FTraceWriterEventBuilder& EventBuilder)
{
	switch (FieldInfo.GetType())
	{
		case FEventFieldInfo::EType::Integer:
		{
			if (FieldInfo.IsSigned())
			{
				switch (FieldInfo.GetTypeSize())
				{
					case 1: // int8
					{
						const int8 Value = EventData.GetValue<int8>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					case 2: // int16
					{
						const int16 Value = EventData.GetValue<int16>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					case 4: // int32
					{
						const int32 Value = EventData.GetValue<int32>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					case 8: // int64
					{
						const int64 Value = EventData.GetValue<int64>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					default:
					{
						// error
						LogTraceTrimmerWarning("Invalid scalar field type: unsupported signed integer size (%u)!", uint32(FieldInfo.GetTypeSize()));
					}
				} // switch (FieldInfo.GetTypeSize())
			}
			else // unsigned
			{
				switch (FieldInfo.GetTypeSize())
				{
					case 1: // uint8
					{
						const uint8 Value = EventData.GetValue<uint8>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					case 2: // uint16
					{
						const uint16 Value = EventData.GetValue<uint16>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					case 4: // uint32
					{
						const uint32 Value = EventData.GetValue<uint32>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					case 8: // uint64
					{
						const uint64 Value = EventData.GetValue<uint64>(FieldInfo.GetName());
						EventBuilder.Field(FieldIndex, Value);
						break;
					}
					default:
					{
						// error
						LogTraceTrimmerWarning("Invalid scalar field type: unsupported unsigned integer size (%u)!", uint32(FieldInfo.GetTypeSize()));
					}
				} // switch (FieldInfo.GetTypeSize())
			}
			break;
		}

		case FEventFieldInfo::EType::Float: // Float32 or Float64
		{
			switch (FieldInfo.GetTypeSize())
			{
				case 4: // float
				{
					const float Value = EventData.GetValue<float>(FieldInfo.GetName());
					EventBuilder.Field(FieldIndex, Value);
					break;
				}
				case 8: // double
				{
					const double Value = EventData.GetValue<double>(FieldInfo.GetName());
					EventBuilder.Field(FieldIndex, Value);
					break;
				}
				default:
				{
					// error
					LogTraceTrimmerWarning("Invalid scalar field type: unsupported float size (%u)!", uint32(FieldInfo.GetTypeSize()));
				}
			} // switch (FieldInfo.GetTypeSize())
			break;
		}

		case FEventFieldInfo::EType::Reference8:
		{
			check(FieldInfo.GetSize() == 1);
			UE::Trace::FEventRef8 RefValue = EventData.GetReferenceValue<uint8>(FieldIndex);
			EventBuilder.Field(FieldIndex, RefValue);
			break;
		}

		case FEventFieldInfo::EType::Reference16:
		{
			check(FieldInfo.GetSize() == 2);
			UE::Trace::FEventRef16 RefValue = EventData.GetReferenceValue<uint16>(FieldIndex);
			EventBuilder.Field(FieldIndex, RefValue);
			break;
		}

		case FEventFieldInfo::EType::Reference32:
		{
			check(FieldInfo.GetSize() == 4);
			UE::Trace::FEventRef32 RefValue = EventData.GetReferenceValue<uint32>(FieldIndex);
			EventBuilder.Field(FieldIndex, RefValue);
			break;
		}

		case FEventFieldInfo::EType::Reference64:
		{
			check(FieldInfo.GetSize() == 8);
			UE::Trace::FEventRef64 RefValue = EventData.GetReferenceValue<uint64>(FieldIndex);
			EventBuilder.Field(FieldIndex, RefValue);
			break;
		}

		default:
		{
			// error
			LogTraceTrimmerWarning("Invalid scalar field type (%u)!", uint32(FieldInfo.GetType()));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::SetCurrentThread(uint32 ThreadId)
{
	const UE::Trace::FTraceWriterThreadInfo* ThreadInfo = TraceWriter.GetThreadInfo(ThreadId);
	if (!ThreadInfo)
	{
		LogTraceTrimmerMessage("Registering thread %u (unknown).", ThreadId);
		constexpr bool bShouldWriteThreadInfo = false;
		TraceWriter.RegisterCustomThread(ThreadId, FAnsiStringView("Unknown"), 0, 0, bShouldWriteThreadInfo);
	}
	TraceWriter.SetCurrentThread(ThreadId);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FTrimAnalyzer::FThreadInfo& FTrimAnalyzer::GetOrAddThread(uint32 ThreadId)
{
	FThreadInfo* FoundThread = ThreadMap.Find(ThreadId);
	if (FoundThread)
	{
		return *FoundThread;
	}
	return ThreadMap.Add(ThreadId, { ThreadId });
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::UpdateThreadTime(const FOnEventContext& Context, uint64 Cycle)
{
	const uint32 ThreadId = Context.ThreadInfo.GetId();
	FThreadInfo& Thread = GetOrAddThread(ThreadId);
	UpdateThreadTime(Thread, Context, Cycle);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::UpdateThreadTime(FThreadInfo& Thread, const FOnEventContext& Context, uint64 Cycle)
{
	if (Cycle > Thread.CurrentCycle)
	{
		const double Time = Context.EventTime.AsSeconds(Cycle);

		Thread.CurrentCycle = Cycle;
		Thread.CurrentTime = Time;

		if (Cycle > SessionCurrentCycle)
		{
			SessionCurrentCycle = Cycle;
			SessionCurrentTime = Time;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::UpdateSessionTime(uint64 Cycle, double Time)
{
	if (Cycle > SessionCurrentCycle)
	{
		SessionCurrentCycle = Cycle;
		SessionCurrentTime = Time;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::ProcessCpuEventBatchV1(const FOnEventContext& Context, const uint8* BufferPtr, uint32 BufferSize)
{
	const FEventData& EventData = Context.EventData;

	const uint32 ThreadId = GetThreadIdField(Context);
	FThreadInfo& Thread = GetOrAddThread(ThreadId);
	uint64 LastCycle = Thread.LastCycle;

	const uint8* BufferEnd = BufferPtr + BufferSize;
	while (BufferPtr < BufferEnd)
	{
		uint64 DecodedCycle = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
		LastCycle += (DecodedCycle >> 1);

		if (DecodedCycle & 1ull)
		{
			uint32 SpecId = (uint32)FTraceAnalyzerUtils::Decode7bit(BufferPtr);
		}
	}
	if (!ensure(BufferPtr == BufferEnd))
	{
		//error
	}

	Thread.LastCycle = LastCycle;
	UpdateThreadTime(Thread, Context, LastCycle);
	if (ThreadId != Context.ThreadInfo.GetId()) // ThreadId has bias (using ThreadId field)
	{
		UpdateThreadTime(Context, LastCycle);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTrimAnalyzer::ProcessCpuEventBatchV2V3(const FOnEventContext& Context, const uint8* BufferPtr, uint32 BufferSize, int32 Version = 3)
{
	const FEventData& EventData = Context.EventData;

	const uint32 ThreadId = Context.ThreadInfo.GetId();
	FThreadInfo& Thread = GetOrAddThread(ThreadId);
	uint64 LastCycle = Thread.LastCycle;

	check(Context.EventTime.GetTimestamp() == 0);
	const uint64 BaseCycle = Context.EventTime.AsCycle64();

	const uint8* BufferEnd = BufferPtr + BufferSize;
	while (BufferPtr < BufferEnd)
	{
		uint64 DecodedCycle = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
		uint64 ActualCycle = (DecodedCycle >> 2);

		// ActualCycle larger or equal to LastCycle means we have a new base value.
		if (ActualCycle < LastCycle)
		{
			ActualCycle += LastCycle;
		}

		// If we late connect we will be joining the cycle stream mid-flow and
		// will have missed out on it's base timestamp. Reconstruct it here.
		if (ActualCycle < BaseCycle)
		{
			ActualCycle += BaseCycle;
		}

		if (DecodedCycle & 2ull) // coroutine
		{
			if (DecodedCycle & 1ull) // Restore
			{
				uint64 CoroutineId = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
				uint32 TimerScopeDepth = (uint32)FTraceAnalyzerUtils::Decode7bit(BufferPtr);
			}
			else // Save
			{
				uint32 TimerScopeDepth = (uint32)FTraceAnalyzerUtils::Decode7bit(BufferPtr);
			}
		}
		else // normal CPU events
		{
			if (DecodedCycle & 1ull)
			{
				uint32 SpecId = (uint32)FTraceAnalyzerUtils::Decode7bit(BufferPtr);
#if 0
				if (Version == 3)
				{
					if (SpecId & 1u) // The last bit is set if this is a metadata id.
					{
						uint32 MetadataId = SpecId >> 1;
					}
					else
					{
						SpecId = SpecId >> 1;
					}
				}
				else // Version == 2
				{
					//SpecId
				}
#endif
			}
		}

		check(ActualCycle > 0);
		LastCycle = ActualCycle;
	}
	if (!ensure(BufferPtr == BufferEnd))
	{
		// error
	}

	Thread.LastCycle = LastCycle;
	UpdateThreadTime(Thread, Context, LastCycle);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

UE::Trace::FAnalysisProcessor TrimAsync(FTrimParameters& Parameters, UE::Trace::IInDataStream& InputDataStream, UE::Trace::IOutDataStream& OutputDataStream)
{
	UE::Trace::FTraceWriter TraceWriter(OutputDataStream);
	FTrimAnalyzer TrimAnalyzer(Parameters, TraceWriter);
	UE::Trace::FAnalysisContext Context;
	Context.AddAnalyzer(TrimAnalyzer);
	return Context.Process(InputDataStream);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

int32 Trim(FTrimParameters& Parameters, UE::Trace::IInDataStream& InputDataStream, UE::Trace::IOutDataStream& OutputDataStream)
{
	UE::Trace::FTraceWriter TraceWriter(OutputDataStream);
	FTrimAnalyzer TrimAnalyzer(Parameters, TraceWriter);
	UE::Trace::FAnalysisContext Context;
	Context.AddAnalyzer(TrimAnalyzer);
	Context.Process(InputDataStream).Wait();
	return (int32)TrimAnalyzer.GetNumErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace TraceServices

#undef LogTraceTrimmerError
#undef LogTraceTrimmerWarning
#undef LogTraceTrimmerMessage
