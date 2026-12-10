// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InsightsAnalyzer.h"
#include "CounterProvider.h"
#include "StatsDecoders.h"
#include "TraceSession.h"

#include "Algo/AnyOf.h"
#include "Algo/IsSorted.h"
#include "Algo/StableSort.h"
#include "TraceServices/Utils.h"

#include <limits>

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
	// A spec after the stat's first batch still resets it at every game frame: the samples are written at the end.
	Spec.bIsResetEveryFrame = Spec.bIsResetEveryFrame || EventData.GetValue<bool>("ShouldClearEveryFrame", false);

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

	// The shared walk owns the byte decode. MCP keeps each op for the end of the analysis (WriteStatSamples), and gives
	// a stat id not yet seen via a Stats::Spec event a "Stat_%u" spec. Unknown-name formatting is frontend policy, not
	// the decoder's.
	TraceAnalysisCore::WalkStatsEventBatch(Context, bV2, ThreadState.LastCycle,
		[this](const TraceAnalysisCore::FDecodedStatOp& Op)
		{
			FStatSpec& Spec = StatSpecs.FindOrAdd(Op.StatId);
			if (Spec.CounterId == InvalidCounterId)
			{
				Spec.Name = FString::Printf(TEXT("Stat_%u"), Op.StatId);

				FCounterInfo& Info = RegisterCounter(Spec);
				Info.Name = Spec.Name;
			}

			FStatOp& StatOp = Spec.Ops.AddDefaulted_GetRef();
			StatOp.Time = Op.Time;
			StatOp.bIsSet =
				Op.Op == TraceAnalysisCore::EOpType::SetInteger || Op.Op == TraceAnalysisCore::EOpType::SetFloat;
			StatOp.bIsFloat = Op.bIsFloat;
			if (Op.bIsFloat)
			{
				StatOp.DoubleValue = Op.DoubleValue;
			}
			else
			{
				// Increment and Decrement too: the decoder gives their amount, +1 or -1.
				StatOp.IntValue = Op.IntValue;
			}
		});
}

void FInsightsAnalyzer::OnAnalysisEnd()
{
	// Game frames come from one thread, so they start in time order; WriteStatSamples needs that, so a trace that says
	// otherwise is sorted.
	TConstArrayView<double> GameFrameStarts;
	TArray<double> SortedGameFrameStarts;
	if (const TArray<double>* Starts = FrameData.FrameStartTimes.Find(0))
	{
		GameFrameStarts = *Starts;
		if (!Algo::IsSorted(GameFrameStarts))
		{
			SortedGameFrameStarts = *Starts;
			SortedGameFrameStarts.Sort();
			GameFrameStarts = SortedGameFrameStarts;
		}
	}

	for (TPair<uint32, FStatSpec>& Pair : StatSpecs)
	{
		WriteStatSamples(Pair.Value, GameFrameStarts);
	}
}

void FInsightsAnalyzer::WriteStatSamples(FStatSpec& Spec, TConstArrayView<double> GameFrameStarts)
{
	if (Spec.Ops.IsEmpty())
	{
		return;
	}

	// As Insights computes a Stats counter (StatsTraceAnalysis.cpp, CountersPrivate.h): the ops apply in time order,
	// whatever order their batches came in. One thread's ops come in time order, so the ops of a stat that one thread
	// changes need no sort; ops at the same time keep the order they came in.
	if (!Algo::IsSortedBy(Spec.Ops, &FStatOp::Time))
	{
		Algo::StableSortBy(Spec.Ops, &FStatOp::Time);
	}

	// An integer stat keeps an int64 value, as Insights does, and its sample is that value as a double; a float stat
	// keeps a double. A float op makes the stat a float one: a stat without a Stats.Spec has no other type.
	const bool bIsFloat = Spec.bIsFloat || Algo::AnyOf(Spec.Ops, [](const FStatOp& Op) { return Op.bIsFloat; });
	int64 IntValue = 0;
	double FloatValue = 0.0;

	TArray<FCounterSample>& Samples = CounterSamplesRef.FindOrAdd(Spec.CounterId);
	Samples.Reserve(Samples.Num() + Spec.Ops.Num());
	auto AddSample = [&Samples](double Time, double Value)
	{
		FCounterSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.Time = Time;
		Sample.Value = Value;
	};

	// A stat the runtime clears every frame goes back to 0 at the first game frame that starts at or after its last op,
	// as Insights resets it: an op at the start time of a frame is still in the frame before. Only a change makes a
	// sample: a reset of a value already 0 adds none.
	int32 NextFrame = 0;
	auto ResetBefore = [&](double Time)
	{
		if (!Spec.bIsResetEveryFrame)
		{
			return;
		}
		const int32 FirstFrame = NextFrame;
		while (NextFrame < GameFrameStarts.Num() && GameFrameStarts[NextFrame] < Time)
		{
			++NextFrame;
		}
		if (NextFrame > FirstFrame && (bIsFloat ? FloatValue != 0.0 : IntValue != 0))
		{
			IntValue = 0;
			FloatValue = 0.0;
			AddSample(GameFrameStarts[FirstFrame], 0.0);
		}
	};

	for (const FStatOp& Op : Spec.Ops)
	{
		ResetBefore(Op.Time);
		if (bIsFloat)
		{
			const double Amount = Op.bIsFloat ? Op.DoubleValue : static_cast<double>(Op.IntValue);
			FloatValue = Op.bIsSet ? Amount : FloatValue + Amount;
			AddSample(Op.Time, FloatValue);
		}
		else
		{
			// The sum wraps where an int64 overflows, as a malformed trace can ask, instead of being undefined.
			IntValue = Op.bIsSet
				? Op.IntValue
				: static_cast<int64>(static_cast<uint64>(IntValue) + static_cast<uint64>(Op.IntValue));
			AddSample(Op.Time, static_cast<double>(IntValue));
		}
	}
	ResetBefore(std::numeric_limits<double>::infinity());

	Spec.Ops.Empty();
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
