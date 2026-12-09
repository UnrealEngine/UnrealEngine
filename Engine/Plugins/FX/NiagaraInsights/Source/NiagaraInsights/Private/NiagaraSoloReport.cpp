// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraSoloReport.h"

#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::NiagaraInsights
{
/** An instance that currently needs solo mode, carried forward until a lifetime event ends the run. */
struct FOpenSoloRun
{
	FString SystemName;
	double StartTime = 0.0;

	/** Start of the stretch over which SegmentReasons has been unchanged, used to attribute per-reason time. */
	double SegmentStartTime = 0.0;
	ENiagaraSoloReason SegmentReasons = ENiagaraSoloReason::None;

	ENiagaraSoloReason UnionReasons = ENiagaraSoloReason::None;
	int32 NumActivateRetries = 0;
	bool bEverRanSolo = false;
};

/** A finished run, kept so that concurrency can be swept once every run has an end time. */
struct FSoloRunInterval
{
	int32 ReportIndex = INDEX_NONE;
	double StartTime = 0.0;
	double EndTime = 0.0;
};

static void FlushSegment(FSoloAssetReport& Report, FOpenSoloRun& Run, double EndTime)
{
	const double SegmentSeconds = FMath::Max(0.0, EndTime - Run.SegmentStartTime);
	for (int32 BitIndex = 0; BitIndex < NumSoloReasonBits; ++BitIndex)
	{
		if (EnumHasAnyFlags(Run.SegmentReasons, ENiagaraSoloReason(1 << BitIndex)))
		{
			Report.ReasonSeconds[BitIndex] += SegmentSeconds;
		}
	}
	Run.SegmentStartTime = EndTime;
}

/**
 * Peak overlap and total covered duration for a set of runs, given their +1 / -1 edges. Sorts in place.
 * Starts sort before ends at equal times, which keeps the running count from going negative on a zero-length run.
 */
static int32 ComputeConcurrency(TArray<TPair<double, int32>>& Deltas, double& OutSpanSeconds)
{
	Deltas.Sort(
		[](const TPair<double, int32>& Lhs, const TPair<double, int32>& Rhs)
		{
			if (Lhs.Key != Rhs.Key)
			{
				return Lhs.Key < Rhs.Key;
			}
			return Lhs.Value > Rhs.Value;
		}
	);

	int32 PeakCount = 0;
	int32 CurrentCount = 0;
	double SpanSeconds = 0.0;
	double SpanStartTime = 0.0;
	for (const TPair<double, int32>& Delta : Deltas)
	{
		if (CurrentCount == 0)
		{
			SpanStartTime = Delta.Key;
		}
		CurrentCount += Delta.Value;
		PeakCount = FMath::Max(PeakCount, CurrentCount);
		if (CurrentCount == 0)
		{
			SpanSeconds += Delta.Key - SpanStartTime;
		}
	}

	OutSpanSeconds = SpanSeconds;
	return PeakCount;
}

/** Accumulator threaded through the event walk, holding the per-asset totals alongside the runs still open. */
struct FSoloReportBuilder
{
	FSoloReport Report;
	TMap<FString, int32> ReportIndexByAsset;
	TMap<FString, FOpenSoloRun> OpenRunByComponent;
	TArray<FSoloRunInterval> RunIntervals;

	int32 FindOrAddReportIndex(const FString& SystemName)
	{
		if (const int32* FoundIndex = ReportIndexByAsset.Find(SystemName))
		{
			return *FoundIndex;
		}

		const int32 NewIndex = Report.Assets.AddDefaulted();
		Report.Assets[NewIndex].SystemName = SystemName;
		ReportIndexByAsset.Add(SystemName, NewIndex);
		return NewIndex;
	}

	void OpenOrExtendRun(const FLifetimeEvent& LifetimeEvent, const FLifetimeEvent::FSoloState& SoloState, bool bIsActivate)
	{
		FOpenSoloRun* Run = OpenRunByComponent.Find(LifetimeEvent.ComponentName);
		if (Run == nullptr)
		{
			FOpenSoloRun& NewRun = OpenRunByComponent.Add(LifetimeEvent.ComponentName);
			NewRun.SystemName = LifetimeEvent.SystemName;
			NewRun.StartTime = LifetimeEvent.Time;
			NewRun.SegmentStartTime = LifetimeEvent.Time;
			NewRun.SegmentReasons = SoloState.SoloReasons;
			NewRun.UnionReasons = SoloState.SoloReasons;
			NewRun.bEverRanSolo = SoloState.bSolo;
			return;
		}

		if (Run->SegmentReasons != SoloState.SoloReasons)
		{
			FlushSegment(Report.Assets[FindOrAddReportIndex(Run->SystemName)], *Run, LifetimeEvent.Time);
			Run->SegmentReasons = SoloState.SoloReasons;
		}

		Run->UnionReasons |= SoloState.SoloReasons;
		Run->bEverRanSolo |= SoloState.bSolo;
		if (bIsActivate)
		{
			++Run->NumActivateRetries;
		}
	}

	void CloseRun(FOpenSoloRun& Run, double EndTime, bool bStuck)
	{
		const int32 ReportIndex = FindOrAddReportIndex(Run.SystemName);
		FSoloAssetReport& AssetReport = Report.Assets[ReportIndex];
		FlushSegment(AssetReport, Run, EndTime);

		const double ClampedEndTime = FMath::Max(Run.StartTime, EndTime);
		const double RunSeconds = ClampedEndTime - Run.StartTime;
		++AssetReport.NumRuns;
		AssetReport.TotalSoloSeconds += RunSeconds;
		AssetReport.LongestRunSeconds = FMath::Max(AssetReport.LongestRunSeconds, RunSeconds);
		AssetReport.NumActivateRetries += Run.NumActivateRetries;
		AssetReport.ReasonMask |= Run.UnionReasons;
		if (!Run.bEverRanSolo)
		{
			++AssetReport.NumRunsNeverRan;
		}
		if (bStuck)
		{
			++AssetReport.NumStuckRuns;
			AssetReport.LongestStuckSeconds = FMath::Max(AssetReport.LongestStuckSeconds, RunSeconds);
		}

		RunIntervals.Add(FSoloRunInterval{ReportIndex, Run.StartTime, ClampedEndTime});
	}

	void CloseRunForComponent(const FString& ComponentName, double EndTime)
	{
		if (FOpenSoloRun* Run = OpenRunByComponent.Find(ComponentName))
		{
			CloseRun(*Run, EndTime, /*bStuck*/ false);
			OpenRunByComponent.Remove(ComponentName);
		}
	}

	/** Fills in the concurrency figures. Must run before the assets are sorted, since the intervals index into them. */
	void ResolveConcurrency()
	{
		TArray<TArray<TPair<double, int32>>> DeltasByReport;
		DeltasByReport.SetNum(Report.Assets.Num());

		TArray<TPair<double, int32>> AllDeltas;
		AllDeltas.Reserve(RunIntervals.Num() * 2);

		for (const FSoloRunInterval& Interval : RunIntervals)
		{
			DeltasByReport[Interval.ReportIndex].Emplace(Interval.StartTime, 1);
			DeltasByReport[Interval.ReportIndex].Emplace(Interval.EndTime, -1);
			AllDeltas.Emplace(Interval.StartTime, 1);
			AllDeltas.Emplace(Interval.EndTime, -1);
		}

		for (int32 ReportIndex = 0; ReportIndex < Report.Assets.Num(); ++ReportIndex)
		{
			FSoloAssetReport& AssetReport = Report.Assets[ReportIndex];
			AssetReport.PeakConcurrentInstances = ComputeConcurrency(DeltasByReport[ReportIndex], AssetReport.ConcurrentSpanSeconds);
		}

		Report.PeakConcurrentInstances = ComputeConcurrency(AllDeltas, Report.ConcurrentSpanSeconds);
	}
};

FSoloReport BuildSoloAssetReport(const TraceServices::IAnalysisSession& Session, double StartTime, double EndTime)
{
	FSoloReportBuilder Builder;

	TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);

	const FNiagaraProvider* Provider = Session.ReadProvider<FNiagaraProvider>(FNiagaraProvider::GetProviderName());
	if (Provider == nullptr)
	{
		return Builder.Report;
	}

	Provider->EnumerateComponentEvent(
		StartTime,
		EndTime,
		[&Builder](const FLifetimeEvent& LifetimeEvent)
		{
			++Builder.Report.NumComponentEvents;
			switch (LifetimeEvent.Payload.GetIndex())
			{
				case 0:
				{
					const FLifetimeEvent::FActivate& Payload = LifetimeEvent.Payload.Get<FLifetimeEvent::FActivate>();
					++Builder.Report.NumActivateEvents;

					// Not bSolo: an instance stuck before it ever ran has no controller yet, so only SoloReasons catches it.
					if (Payload.SoloState.SoloReasons != ENiagaraSoloReason::None)
					{
						++Builder.Report.NumActivateEventsNeedingSolo;
						Builder.OpenOrExtendRun(LifetimeEvent, Payload.SoloState, /*bIsActivate*/ true);
					}
					else
					{
						Builder.CloseRunForComponent(LifetimeEvent.ComponentName, LifetimeEvent.Time);
					}
					break;
				}

				case 1:
				case 2:
				{
					Builder.CloseRunForComponent(LifetimeEvent.ComponentName, LifetimeEvent.Time);
					break;
				}

				case 3:
				{
					const FLifetimeEvent::FSoloModeChanged& Payload = LifetimeEvent.Payload.Get<FLifetimeEvent::FSoloModeChanged>();
					if (Payload.SoloState.SoloReasons != ENiagaraSoloReason::None)
					{
						Builder.OpenOrExtendRun(LifetimeEvent, Payload.SoloState, /*bIsActivate*/ false);
					}
					else
					{
						Builder.CloseRunForComponent(LifetimeEvent.ComponentName, LifetimeEvent.Time);
					}
					break;
				}
			}
		}
	);

	// Anything still open outlived the range without leaving solo mode, which is the signal we are looking for.
	for (TPair<FString, FOpenSoloRun>& OpenRun : Builder.OpenRunByComponent)
	{
		Builder.CloseRun(OpenRun.Value, EndTime, /*bStuck*/ true);
	}

	Builder.ResolveConcurrency();

	Builder.Report.Assets.Sort(
		[](const FSoloAssetReport& Lhs, const FSoloAssetReport& Rhs)
		{
			if (Lhs.LongestStuckSeconds != Rhs.LongestStuckSeconds)
			{
				return Lhs.LongestStuckSeconds > Rhs.LongestStuckSeconds;
			}
			return Lhs.TotalSoloSeconds > Rhs.TotalSoloSeconds;
		}
	);

	return Builder.Report;
}

} // namespace UE::NiagaraInsights
