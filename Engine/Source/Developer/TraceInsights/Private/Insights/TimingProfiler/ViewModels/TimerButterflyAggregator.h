// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceServices
#include "TraceServices/Model/TimingProfiler.h"

// TraceInsights
#include "Insights/TimingProfiler/ViewModels/StatsAggregator.h"
#include "Insights/TimingProfiler/ViewModels/TimerAggregator.h" // for ETimerAggregationMode

namespace TraceServices
{
	class IAnalysisSession;
	class ITimingProfilerButterfly;
}

namespace UE::Insights::TimingProfiler
{

class FTimerButterflyAggregator : public FStatsAggregator
{
public:
	FTimerButterflyAggregator() : FStatsAggregator(TEXT("Butterfly")) {}
	virtual ~FTimerButterflyAggregator() = default;

	TraceServices::ITimingProfilerButterfly* GetResultButterfly() const;
	void ResetResults();

	ETimerAggregationMode GetAggregationMode() const { return AggregationMode; }
	void SetAggregationMode(ETimerAggregationMode InAggregationMode) { AggregationMode = InAggregationMode; }

protected:
	virtual IStatsAggregationWorker* CreateWorker(TSharedPtr<const TraceServices::IAnalysisSession> InSession) override;

private:
	ETimerAggregationMode AggregationMode = ETimerAggregationMode::Instance;
};

} // namespace UE::Insights::TimingProfiler
