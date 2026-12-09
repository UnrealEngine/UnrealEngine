// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraRangeStats.h"

#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"
#include "NiagaraProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::NiagaraInsights
{

static void Accumulate(FNiagaraSystemStats& System, ENiagaraStatMetric Metric, double Value)
{
	const int32 Index = int32(Metric);
	System.Sum[Index] += Value;
	System.Peak[Index] = FMath::Max(System.Peak[Index], Value);
}

static FNiagaraSystemStats& FindOrAddSystem(FNiagaraRangeStats& Stats, TMap<FString, int32>& IndexBySystem, const FString& SystemName)
{
	if (const int32* ExistingIndex = IndexBySystem.Find(SystemName))
	{
		return Stats.Systems[*ExistingIndex];
	}
	const int32 NewIndex = Stats.Systems.AddDefaulted();
	Stats.Systems[NewIndex].SystemName = SystemName;
	IndexBySystem.Add(SystemName, NewIndex);
	return Stats.Systems[NewIndex];
}

bool IsRenderThreadMetric(ENiagaraStatMetric Metric)
{
	switch (Metric)
	{
		case ENiagaraStatMetric::InstancesRT:
		case ENiagaraStatMetric::InstancesGpu:
		case ENiagaraStatMetric::RenderThreadTotal:
		case ENiagaraStatMetric::RenderUpdate:
		case ENiagaraStatMetric::GetDynamicMeshElements:
		case ENiagaraStatMetric::GpuTime:
			return true;
		default:
			return false;
	}
}

bool IsGaugeMetric(ENiagaraStatMetric Metric)
{
	// Instance counts are a level too, but summed they give instance-frames, which is still a measure of usage.
	switch (Metric)
	{
		case ENiagaraStatMetric::Memory:
			return true;
		default:
			return false;
	}
}

double FNiagaraSystemStats::GetValue(ENiagaraStatMetric Metric, ENiagaraStatMode Mode) const
{
	const int32 Index = int32(Metric);
	switch (Mode)
	{
		case ENiagaraStatMode::PeakFrame:
		{
			return Peak[Index];
		}
		case ENiagaraStatMode::AveragePerFrame:
		{
			// Dividing by the range's frame count instead would just rescale the Total ranking.
			const int32 NumFrames = IsRenderThreadMetric(Metric) ? NumFramesRT : NumFramesGT;
			return NumFrames > 0 ? Sum[Index] / double(NumFrames) : 0.0;
		}
		default:
		{
			// A gauge has no meaningful sum, so fall back to its high water mark.
			return IsGaugeMetric(Metric) ? Peak[Index] : Sum[Index];
		}
	}
}

FNiagaraRangeStats BuildRangeStats(const TraceServices::IAnalysisSession& Session, double StartTime, double EndTime)
{

	FNiagaraRangeStats Result;

	TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);

	const FNiagaraProvider* Provider = Session.ReadProvider<FNiagaraProvider>(FNiagaraProvider::GetProviderName());
	if (Provider == nullptr)
	{
		return Result;
	}

	TMap<FString, int32> IndexBySystem;

	Provider->EnumeratePerformance_GT(StartTime, EndTime, false,
		[&Result, &IndexBySystem](const FSystemPerformanceFrame_GT& Frame)
		{
			++Result.NumFramesGT;
			for (const TPair<FString, FSystemPerformanceFrame_GT::FStats>& Pair : Frame.SystemData)
			{
				const FSystemPerformanceFrame_GT::FStats& Stats = Pair.Value;
				FNiagaraSystemStats& System = FindOrAddSystem(Result, IndexBySystem, Pair.Key);
				++System.NumFramesGT;

				const double TickGameThreadMs = Stats.TickGameThreadSeconds * 1000.0;
				const double TickConcurrentMs = Stats.TickConcurrentSeconds * 1000.0;
				const double FinalizeMs = Stats.FinalizeSeconds * 1000.0;
				const double EndOfFrameMs = Stats.EndOfFrameSeconds * 1000.0;
				const double ActivationMs = Stats.ActivationSeconds * 1000.0;
				const double WaitMs = Stats.WaitSeconds * 1000.0;

				Accumulate(System, ENiagaraStatMetric::InstancesGT, double(Stats.NumInstances));
				Accumulate(System, ENiagaraStatMetric::TickGameThread, TickGameThreadMs);
				Accumulate(System, ENiagaraStatMetric::TickConcurrent, TickConcurrentMs);
				Accumulate(System, ENiagaraStatMetric::Finalize, FinalizeMs);
				Accumulate(System, ENiagaraStatMetric::EndOfFrame, EndOfFrameMs);
				Accumulate(System, ENiagaraStatMetric::Activation, ActivationMs);
				Accumulate(System, ENiagaraStatMetric::Wait, WaitMs);
				Accumulate(System, ENiagaraStatMetric::GameThreadTotal,
					TickGameThreadMs + TickConcurrentMs + FinalizeMs + EndOfFrameMs + ActivationMs + WaitMs);
				Accumulate(System, ENiagaraStatMetric::Memory, double(Stats.MemoryBytes));
			}
		});

	Provider->EnumeratePerformance_RT(StartTime, EndTime, false,
		[&Result, &IndexBySystem](const FSystemPerformanceFrame_RT& Frame)
		{
			++Result.NumFramesRT;
			for (const TPair<FString, FSystemPerformanceFrame_RT::FStats>& Pair : Frame.SystemData)
			{
				const FSystemPerformanceFrame_RT::FStats& Stats = Pair.Value;
				FNiagaraSystemStats& System = FindOrAddSystem(Result, IndexBySystem, Pair.Key);
				++System.NumFramesRT;

				const double RenderUpdateMs = Stats.RenderUpdateSeconds * 1000.0;
				const double GetDynamicMeshElementsMs = Stats.GetDynamicMeshElementsSeconds * 1000.0;

				Accumulate(System, ENiagaraStatMetric::InstancesRT, double(Stats.NumInstances));
				Accumulate(System, ENiagaraStatMetric::InstancesGpu, double(Stats.GpuNumInstances));
				Accumulate(System, ENiagaraStatMetric::RenderUpdate, RenderUpdateMs);
				Accumulate(System, ENiagaraStatMetric::GetDynamicMeshElements, GetDynamicMeshElementsMs);
				Accumulate(System, ENiagaraStatMetric::RenderThreadTotal, RenderUpdateMs + GetDynamicMeshElementsMs);
				Accumulate(System, ENiagaraStatMetric::GpuTime, double(Stats.GpuTotalMicroseconds) / 1000.0);
			}
		});

	return Result;
}

} // namespace UE::NiagaraInsights
