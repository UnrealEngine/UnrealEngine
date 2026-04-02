// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Map.h"
#include "Containers/AnsiString.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

// TraceAnalysis
#include "Trace/Analyzer.h"

namespace UE::Trace
{
	class FTraceWriter;
	class FTraceWriterEventBuilder;
}

namespace TraceServices
{

struct FTrimParameters;

class FTrimAnalyzer : public UE::Trace::IAnalyzer
{
private:
	struct FEventInfo
	{
		const FEventTypeInfo* TypeInfo = nullptr;
		uint32 WriterEventId = ~0u;
		bool bIsFilteredOut = false;
	};

	struct FNameFilterPattern
	{
		FAnsiString LoggerName;
		FAnsiString EventName;
	};

	struct FNameFilter
	{
		bool IsEmpty() const { return Patterns.IsEmpty(); }

		TArray<FNameFilterPattern> Patterns;
	};

	enum class EKnownEvent : uint32
	{
		Invalid,

		Trace_NewEvent,
		//Trace_NewTrace,
		//Trace_ThreadTiming,
		//Trace_ThreadInfo,
		//Trace_ThreadGroupBegin,
		//Trace_ThreadGroupEnd,
		//Trace_ChannelAnnounce_Old, // "$Trace", deprecated in 4.26

		//Trace_ChannelAnnounce, // "Trace", new in 4.26
		//Trace_ChannelToggle,

		//Diagnostics_Session,
		//Diagnostics_Session2,

		//Misc_CreateThread,
		//Misc_SetThreadGroup,
		//Misc_BeginThreadGroupScope,
		//Misc_BookmarkSpec,
		Misc_Bookmark,
		Misc_ScreenshotHeader,
		//Misc_ScreenshotChunk,
		Misc_RegionBegin,
		Misc_RegionBeginWithId,
		Misc_RegionEnd,
		Misc_RegionEndWithId,
		//Misc_BeginGameFrame, // deprecated
		//Misc_EndGameFrame, // deprecated
		//Misc_BeginRenderFrame, // deprecated
		//Misc_EndRenderFrame, // deprecated
		Misc_BeginFrame,
		Misc_EndFrame,

		//Logging_LogCategory,
		//Logging_LogMessageSpec,
		Logging_LogMessage,

		PlatformFile_BeginOpen,
		PlatformFile_EndOpen,
		PlatformFile_BeginRead,
		PlatformFile_EndRead,
		PlatformFile_BeginClose,
		PlatformFile_EndClose,

		//LoadTime_ClassInfo,
		//LoadTime_NewAsyncPackage,

		//GpuProfiler_EventSpec, // old GpuProfiler, deprecated
		//GpuProfiler_Frame, // old GpuProfiler, deprecated
		//GpuProfiler_Frame2, // old GpuProfiler, deprecated
		//GpuProfiler_Init,
		//GpuProfiler_QueueSpec,
		//GpuProfiler_EventFrameBoundary,
		//GpuProfiler_EventBreadcrumbSpec,
		GpuProfiler_EventBeginBreadcrumb,
		GpuProfiler_EventEndBreadcrumb,
		GpuProfiler_EventBeginWork,
		GpuProfiler_EventEndWork,
		GpuProfiler_EventWait,
		//GpuProfiler_EventStats,
		GpuProfiler_SignalFence,
		GpuProfiler_WaitFence,

		//CpuProfiler_EventSpec,
		//CpuProfiler_MetadataSpec, // added in UE 5.x
		CpuProfiler_Metadata, // added in UE 5.x
		CpuProfiler_EventBatchV3, // added in UE 5.6
		CpuProfiler_EventBatchV2, // backward compatibility; added in UE 5.1, removed in 5.6
		CpuProfiler_EventBatch, // backward compatibility; removed in UE 5.1
		CpuProfiler_EndCapture, // backward compatibility; removed in UE 5.1
		CpuProfiler_EndThread, // "Cycle" field added in UE 5.4

		//Stats_Spec,

		//Counters_Spec,

		//CsvProfiler_RegisterCategory,
		//CsvProfiler_DefineInlineStat,
		//CsvProfiler_DefineDeclaredStat,
		//CsvProfiler_Metadata,
		//CsvProfiler_BeginCapture,

		Memory_Marker,

		LLM_TagValue,
		//LLM_TagsSpec,
		//LLM_TrackerSpec,

		SlateTrace_AddWidget,

		Count
	};

	typedef TFunction<void(const FOnEventContext& Context)> KnownEventCallback;

	struct FKnownEvent
	{
		uint32 Id = InvalidEventId;
		KnownEventCallback Callback = nullptr;
	};

	struct FThreadInfo
	{
		uint32 Id = 0;
		uint64 LastCycle = 0; // for CpuProfiler.EventBatch decoding
		uint64 CurrentCycle = 0;
		double CurrentTime = 0.0;
	};

public:
	FTrimAnalyzer(FTrimParameters& InParameters, UE::Trace::FTraceWriter& InTraceWriter);
	virtual ~FTrimAnalyzer();

	uint32 GetNumErrors() const { return NumErrors; }
	uint32 GetNumWarnings() const { return NumWarnings; }

private:
	void InitNameFilter(FAnsiString InFilter, FNameFilter& OutNameFilter);
	bool FilterByEventName(const ANSICHAR* LoggerName, const ANSICHAR* EventName);

	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual void OnAnalysisEnd() override;
	virtual void OnVersion(uint32 InTransportVersion, uint32 InProtocolVersion) /* override */;
	virtual bool OnNewEvent(uint16 RouteId, const FEventTypeInfo& TypeInfo) override;
	virtual bool OnEvent(uint16 RouteId, EStyle, const FOnEventContext& Context) override;

	void WriteArrayField(uint32 FieldIndex, const UE::Trace::IAnalyzer::FEventFieldInfo& FieldInfo, const UE::Trace::IAnalyzer::FEventData& EventData, UE::Trace::FTraceWriterEventBuilder& EventBuilder);
	void WriteScalarField(uint32 FieldIndex, const UE::Trace::IAnalyzer::FEventFieldInfo& FieldInfo, const UE::Trace::IAnalyzer::FEventData& EventData, UE::Trace::FTraceWriterEventBuilder& EventBuilder);

	FThreadInfo& GetOrAddThread(uint32 ThreadId);
	void SetCurrentThread(uint32 ThreadId);
	void UpdateThreadTime(const FOnEventContext& Context, uint64 Cycle);
	void UpdateThreadTime(FThreadInfo& Thread, const FOnEventContext& Context, uint64 Cycle);
	void UpdateSessionTime(uint64 Cycle, double Time);

	bool IsKnownEvent(uint32 EventId, EKnownEvent KnownEvent) const
	{
		return EventId == KnownEvents[(int)KnownEvent].Id;
	}
	void RegisterCallbacksForKnownEvents();
	void ProcessKnownEvent(uint32 EventId, const ANSICHAR* LoggerName, const ANSICHAR* EventName);

	void ProcessCpuEventBatchV1(const FOnEventContext& Context, const uint8* BufferPtr, uint32 BufferSize);
	void ProcessCpuEventBatchV2V3(const FOnEventContext& Context, const uint8* BufferPtr, uint32 BufferSize, int32 Version);

private:
	FTrimParameters& Parameters;
	UE::Trace::FTraceWriter& TraceWriter;

	uint32 TransportVersion = 4;
	uint32 ProtocolVersion = 7;

	TMap<uint32, FThreadInfo> ThreadMap; // ThreadId --> FThreadInfo
	TMap<uint32, FEventInfo> EventInfos; // EventId --> FEventInfo
	FEventInfo EmptyEventInfo;

	uint64 AnalysisBeginTimestamp = 0; // realtime timestamp

	uint64 SessionCycleFrequency = 0;
	uint64 SessionStartCycle = 0;
	double SessionStartTimeSinceEpoch = 0.0;

	uint64 SessionCurrentCycle = 0; // absolute session time
	double SessionCurrentTime = 0.0; // relative session time, in [seconds]

	FNameFilter IncludeFilter;
	FNameFilter ExcludeFilter;

	static constexpr uint32 InvalidEventId = ~0u;
	static constexpr uint32 MaxKnownEventId = 0xFFFF;

	static constexpr uint32 InvalidWriterEventId = ~0u;

	uint32 TraceNewTraceEventId = InvalidEventId;
	bool bIsTraceNewTraceEventDetected = false;

	uint32 TraceThreadInfoEventId = InvalidEventId;

	FKnownEvent KnownEvents[(int)EKnownEvent::Count];
	EKnownEvent KnownEventMap[MaxKnownEventId + 1]; // index == EventId --> EKnownEvent

	uint32 NumErrors = 0;
	uint32 NumWarnings = 0;
};

} // namespace TraceServices
