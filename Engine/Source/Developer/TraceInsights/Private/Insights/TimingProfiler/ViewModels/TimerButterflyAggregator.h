// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceServices
#include "TraceServices/Model/TimingProfiler.h"

// TraceInsights
#include "Insights/TimingProfiler/ViewModels/StatsAggregator.h"
#include "Insights/TimingProfiler/ViewModels/TimerAggregator.h"

namespace TraceServices
{
	class IAnalysisSession;
	class ITimingProfilerButterfly;
}

namespace UE::Insights::TimingProfiler
{

class FTimerButterflyAggregator : public FFrameStatsAggregator
{
public:
	FTimerButterflyAggregator() : FFrameStatsAggregator(TEXT("Butterfly")) {}
	virtual ~FTimerButterflyAggregator() = default;

	TraceServices::ITimingProfilerButterfly* GetResultButterfly() const;
	void ResetResults();

protected:
	virtual IStatsAggregationWorker* CreateWorker(TSharedPtr<const TraceServices::IAnalysisSession> InSession) override;
	virtual void OnFinishAggregation() override;
};

} // namespace UE::Insights::TimingProfiler
