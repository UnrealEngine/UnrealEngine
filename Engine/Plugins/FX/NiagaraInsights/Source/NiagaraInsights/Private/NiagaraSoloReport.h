// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "NiagaraProvider.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE::NiagaraInsights
{

/** Solo-mode totals for one system asset. Per asset, not per component: dynamic spawns have no reusable identity. */
struct FSoloAssetReport
{
	FString SystemName;

	/** Number of distinct periods spent needing solo mode, summed across all instances of this asset. */
	int32 NumRuns = 0;

	/** Runs still in solo mode at the end of the range - the instances most likely to be stuck. */
	int32 NumStuckRuns = 0;

	/** Instance-seconds spent in solo, so concurrent instances can push this past the trace duration. */
	double TotalSoloSeconds = 0.0;

	/** Most instances of this asset in solo at the same moment, which is the worst-frame solo tick count. */
	int32 PeakConcurrentInstances = 0;

	/** Wall-clock time at least one instance was in solo, so unlike TotalSoloSeconds it cannot exceed the range. */
	double ConcurrentSpanSeconds = 0.0;

	/** Mean concurrent instances while any were in solo. Averaging over the whole range instead would just dilute by how little of it was affected. */
	double GetAverageConcurrentInstances() const
	{
		return ConcurrentSpanSeconds > 0.0 ? TotalSoloSeconds / ConcurrentSpanSeconds : 0.0;
	}

	double LongestRunSeconds = 0.0;

	/** Longest run that never left solo mode. The primary ranking signal for triage. */
	double LongestStuckSeconds = 0.0;

	/** Activate re-entries while already needing solo. A failed readiness check retries every tick, so high means stuck. */
	int32 NumActivateRetries = 0;

	/** Runs where no controller ever reported solo, which is what a permanent wait on PSO precaching looks like. */
	int32 NumRunsNeverRan = 0;

	/** Union of every reason seen across all runs. */
	ENiagaraSoloReason ReasonMask = ENiagaraSoloReason::None;

	/** Instance-seconds attributed to each reason bit. A run with several reasons set contributes to each. */
	double ReasonSeconds[NumSoloReasonBits] = {};
};

struct FSoloReport
{
	/** One entry per system asset that needed solo mode, most likely stuck first. */
	TArray<FSoloAssetReport> Assets;

	/** Most instances in solo at the same moment across every asset, which is the worst frame for solo tick cost. Peaks land at different moments, so this is not the sum of the per-asset peaks. */
	int32 PeakConcurrentInstances = 0;

	/** Wall-clock time at least one instance of any asset was in solo. Divide the summed instance-seconds by this for the mean concurrent count. */
	double ConcurrentSpanSeconds = 0.0;

	/** Events scanned. Zero means the trace has no Niagara component data at all, not that nothing was stuck. */
	int32 NumComponentEvents = 0;

	/** Activate events scanned, of which NumActivateEventsNeedingSolo asked for solo mode. */
	int32 NumActivateEvents = 0;
	int32 NumActivateEventsNeedingSolo = 0;
};

/**
 * Reconstructs solo-mode runs from the component lifetime events in [StartTime, EndTime], aggregated per asset.
 * Runs still open at EndTime count as stuck, so select to the end of the trace to mean "never resolved".
 * Only runs with an event inside the range are seen; a run already solo before it with no events in it is missed.
 */
FSoloReport BuildSoloAssetReport(const TraceServices::IAnalysisSession& Session, double StartTime, double EndTime);

} // namespace UE::NiagaraInsights
