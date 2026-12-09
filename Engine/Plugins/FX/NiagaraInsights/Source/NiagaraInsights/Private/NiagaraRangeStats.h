// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE::NiagaraInsights
{

/** Every per-system value the stats page can rank or display. */
enum class ENiagaraStatMetric : uint8
{
	InstancesGT,
	InstancesRT,
	InstancesGpu,

	GameThreadTotal,
	TickGameThread,
	TickConcurrent,
	Finalize,
	EndOfFrame,
	Activation,
	Wait,

	RenderThreadTotal,
	RenderUpdate,
	GetDynamicMeshElements,

	GpuTime,

	Memory,

	Count
};

inline constexpr int32 NumNiagaraStatMetrics = int32(ENiagaraStatMetric::Count);

/** How a metric is reduced over the frames in the selected range. */
enum class ENiagaraStatMode : uint8
{
	Total,
	AveragePerFrame,
	PeakFrame,
};

/** How a metric's value should be rendered. */
enum class ENiagaraStatUnit : uint8
{
	Count,
	Milliseconds,
	Bytes,
};

/** True for metrics sourced from render thread frames, which are counted separately from game thread frames. */
bool IsRenderThreadMetric(ENiagaraStatMetric Metric);

/** True for metrics that measure a level rather than an amount of work, so summing them across frames is meaningless. */
bool IsGaugeMetric(ENiagaraStatMetric Metric);

/** One system asset's values over the selected range. */
struct FNiagaraSystemStats
{
	FString SystemName;
	double Sum[NumNiagaraStatMetrics] = {};
	double Peak[NumNiagaraStatMetrics] = {};
	/** Frames this system was present in, which is what AveragePerFrame divides by. */
	int32 NumFramesGT = 0;
	int32 NumFramesRT = 0;

	double GetValue(ENiagaraStatMetric Metric, ENiagaraStatMode Mode) const;
};

struct FNiagaraRangeStats
{
	TArray<FNiagaraSystemStats> Systems;
	/** Frames scanned. Zero means the trace has no Niagara performance data at all, not that nothing was running. */
	int32 NumFramesGT = 0;
	int32 NumFramesRT = 0;
};

/** Accumulates per-system totals and worst-frame peaks from the performance frames in [StartTime, EndTime]. */
FNiagaraRangeStats BuildRangeStats(const TraceServices::IAnalysisSession& Session, double StartTime, double EndTime);

} // namespace UE::NiagaraInsights
