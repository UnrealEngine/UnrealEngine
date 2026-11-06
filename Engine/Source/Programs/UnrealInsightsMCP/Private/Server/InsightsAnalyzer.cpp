// Copyright Epic Games, Inc. All Rights Reserved.

#include "InsightsAnalyzer.h"
#include "CounterProvider.h"
#include "StatsDecoders.h"
#include "TraceSession.h"

#include "TraceServices/Utils.h"

FInsightsAnalyzer::FInsightsAnalyzer(
	FSessionMetadata& InMetadata,
	FFrameData& InFrameData,
	TMap<uint32, FCounterInfo>& InCounterInfoMap,
	TMap<uint32, TArray<FCounterSample>>& InCounterSamples,
	TraceAnalysisCore::FCounterProvider& InCounterProvider)
	: Metadata(InMetadata)
	, FrameData(InFrameData)
	, CounterInfoMapRef(InCounterInfoMap)
	, CounterSamplesRef(InCounterSamples)
	, CounterProvider(InCounterProvider)
{
}

void FInsightsAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	FInterfaceBuilder& Builder = Context.InterfaceBuilder;
	Builder.RouteEvent(RouteId_DiagSession2, "Diagnostics", "Session2");
	Builder.RouteEvent(RouteId_BeginFrame, "Misc", "BeginFrame");
	Builder.RouteEvent(RouteId_StatsSpec, "Stats", "Spec");
	Builder.RouteEvent(RouteId_StatsEventBatch, "Stats", "EventBatch");
	Builder.RouteEvent(RouteId_StatsEventBatch2, "Stats", "EventBatch2");
}

bool FInsightsAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	switch (RouteId)
	{
	case RouteId_DiagSession2:
		OnDiagnosticsSession2(Context);
		break;
	case RouteId_BeginFrame:
		OnBeginFrame(Context);
		break;
	case RouteId_StatsSpec:
		OnStatsSpec(Context);
		break;
	case RouteId_StatsEventBatch:
		OnStatsEventBatch(Context, /*bV2=*/false);
		break;
	case RouteId_StatsEventBatch2:
		OnStatsEventBatch(Context, /*bV2=*/true);
		break;
	default:
		break;
	}
	return true;
}

void FInsightsAnalyzer::OnDiagnosticsSession2(const FOnEventContext& Context)
{
	const FEventData& EventData = Context.EventData;

	EventData.GetString("Platform", Metadata.Platform);
	EventData.GetString("AppName", Metadata.AppName);
	EventData.GetString("ProjectName", Metadata.ProjectName);
	EventData.GetString("Branch", Metadata.Branch);
	EventData.GetString("BuildVersion", Metadata.BuildVersion);
	EventData.GetString("CommandLine", Metadata.CommandLine);
	Metadata.Changelist = EventData.GetValue<uint32>("Changelist", 0);
	Metadata.ConfigurationType = EventData.GetValue<uint8>("ConfigurationType", 0);
	Metadata.TargetType = EventData.GetValue<uint8>("TargetType", 0);
	Metadata.bIsValid = true;
}

void FInsightsAnalyzer::OnBeginFrame(const FOnEventContext& Context)
{
	const FEventData& EventData = Context.EventData;
	uint8 FrameType = EventData.GetValue<uint8>("FrameType", 0);
	uint64 Cycle = EventData.GetValue<uint64>("Cycle", 0);
	double Time = Context.EventTime.AsSeconds(Cycle);

	FrameData.FrameStartTimes.FindOrAdd(FrameType).Add(Time);
}

void FInsightsAnalyzer::OnStatsSpec(const FOnEventContext& Context)
{
	const FEventData& EventData = Context.EventData;
	uint32 StatId = EventData.GetValue<uint32>("Id", 0);

	FStatSpec& Spec = StatSpecs.FindOrAdd(StatId);

	if (!EventData.GetString("Name", Spec.Name))
	{
		const uint8* Attachment = EventData.GetAttachment();
		if (Attachment)
		{
			Spec.Name = FString(reinterpret_cast<const ANSICHAR*>(Attachment));
		}
	}
	EventData.GetString("Group", Spec.Group);
	Spec.bIsFloat = EventData.GetValue<bool>("IsFloatingPoint", false);

	// Assign a counter ID and register in session (may already exist from early batch)
	FCounterInfo& Info = (Spec.CounterId != InvalidCounterId) ? CounterInfoMapRef.FindChecked(Spec.CounterId) : RegisterCounter(Spec);
	Info.Name = Spec.Name;
	Info.Group = Spec.Group;
	Info.bIsFloat = Spec.bIsFloat;
}

void FInsightsAnalyzer::OnStatsEventBatch(const FOnEventContext& Context, bool bV2)
{
	uint32 ThreadId = TraceAnalysisCore::GetThreadIdField(Context);
	FThreadState& ThreadState = GetThreadState(ThreadId);

	// The shared walk owns the byte decode; MCP's disposition is to promote every op to a double
	// counter sample (integer ops included) and to auto-create a "Stat_%u" spec for any id not yet
	// seen via a Stats::Spec event. Promotion and unknown-name formatting are frontend policy, not
	// the decoder's.
	TraceAnalysisCore::WalkStatsEventBatch(Context, bV2, ThreadState.LastCycle,
		[this](const TraceAnalysisCore::FDecodedStatOp& Op)
		{
			const double Value = Op.bIsFloat ? Op.DoubleValue : static_cast<double>(Op.IntValue);

			FStatSpec& Spec = StatSpecs.FindOrAdd(Op.StatId);
			if (Spec.CounterId == InvalidCounterId)
			{
				Spec.Name = FString::Printf(TEXT("Stat_%u"), Op.StatId);

				FCounterInfo& Info = RegisterCounter(Spec);
				Info.Name = Spec.Name;
			}

			FCounterSample Sample;
			Sample.Time = Op.Time;
			Sample.Value = Value;
			CounterSamplesRef.FindOrAdd(Spec.CounterId).Add(Sample);
		});
}

FCounterInfo& FInsightsAnalyzer::RegisterCounter(FStatSpec& Spec)
{
	Spec.CounterId = CounterProvider.AllocateCounterId();
	FCounterInfo& Info = CounterInfoMapRef.Add(Spec.CounterId);
	Info.CounterId = Spec.CounterId;
	return Info;
}

FInsightsAnalyzer::FThreadState& FInsightsAnalyzer::GetThreadState(uint32 ThreadId)
{
	TSharedPtr<FThreadState>& Slot = ThreadStates.FindOrAdd(ThreadId);
	if (!Slot.IsValid())
	{
		Slot = MakeShared<FThreadState>();
	}
	return *Slot;
}
