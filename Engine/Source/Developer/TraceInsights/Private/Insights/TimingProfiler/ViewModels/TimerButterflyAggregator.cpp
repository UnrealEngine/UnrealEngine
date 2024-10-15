// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimerButterflyAggregator.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/TimingProfiler.h"

// TraceInsights
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/Tracks/ThreadTimingTrack.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"
#include "Insights/TimingProfiler/Widgets/STimingProfilerWindow.h"
#include "Insights/Widgets/STimingView.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimerButterflyAggregationWorker
////////////////////////////////////////////////////////////////////////////////////////////////////

class FTimerButterflyAggregationWorker : public IStatsAggregationWorker
{
public:
	FTimerButterflyAggregationWorker(TSharedPtr<const TraceServices::IAnalysisSession> InSession,
									 double InStartTime,
									 double InEndTime,
									 bool bInIncludeOldGpu1,
									 bool bInIncludeOldGpu2,
									 const TSet<uint32>& InGpuQueues,
									 const TSet<uint32>& InCpuThreads)
		: Session(InSession)
		, StartTime(InStartTime)
		, EndTime(InEndTime)
		, bIncludeOldGpu1(bInIncludeOldGpu1)
		, bIncludeOldGpu2(bInIncludeOldGpu2)
		, GpuQueues(InGpuQueues)
		, CpuThreads(InCpuThreads)
		, ResultButterfly()
	{
	}

	virtual ~FTimerButterflyAggregationWorker() {}

	virtual void DoWork(TSharedPtr<TraceServices::FCancellationToken> CancellationToken) override;

	TraceServices::ITimingProfilerButterfly* GetResultButterfly() const { return ResultButterfly.Get(); }
	void ResetResults() { ResultButterfly.Reset(); }

private:
	TSharedPtr<const TraceServices::IAnalysisSession> Session;
	double StartTime;
	double EndTime;
	bool bIncludeOldGpu1;
	bool bIncludeOldGpu2;
	TSet<uint32> GpuQueues;
	TSet<uint32> CpuThreads;
	TUniquePtr<TraceServices::ITimingProfilerButterfly> ResultButterfly;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimerButterflyAggregationWorker::DoWork(TSharedPtr<TraceServices::FCancellationToken> CancellationToken)
{
	if (Session.IsValid() && TraceServices::ReadTimingProfilerProvider(*Session.Get()))
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
		const TraceServices::ITimingProfilerProvider& TimingProfilerProvider = *TraceServices::ReadTimingProfilerProvider(*Session.Get());

		if (StartTime <= Session->GetDurationSeconds())
		{
			TraceServices::FCreateButterflyParams Params;
			Params.IntervalStart = StartTime;
			Params.IntervalEnd = FMath::Min(Session->GetDurationSeconds(), EndTime);
			Params.bIncludeOldGpu1 = bIncludeOldGpu1;
			Params.bIncludeOldGpu2 = bIncludeOldGpu2;
			Params.GpuQueueFilter = [this](uint32 QueueId) { return GpuQueues.Contains(QueueId); };
			Params.CpuThreadFilter = [this](uint32 ThreadId) { return CpuThreads.Contains(ThreadId); };

			ResultButterfly.Reset(TimingProfilerProvider.CreateButterfly(Params));
		}
		else
		{
			// Exclude all GPU and CPU timelines, to receive empty results (in case infinite events are in the session).
			TraceServices::FCreateButterflyParams Params;
			Params.IntervalStart = StartTime;
			Params.IntervalEnd = EndTime;

			ResultButterfly.Reset(TimingProfilerProvider.CreateButterfly(Params));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimerButterflyAggregator
////////////////////////////////////////////////////////////////////////////////////////////////////

IStatsAggregationWorker* FTimerButterflyAggregator::CreateWorker(TSharedPtr<const TraceServices::IAnalysisSession> InSession)
{
	bool bIsOldGpu1TrackVisible = false;
	bool bIsOldGpu2TrackVisible = false;
	TSet<uint32> GpuQueues;
	TSet<uint32> CpuThreads;

	TSharedPtr<STimingProfilerWindow> Wnd = FTimingProfilerManager::Get()->GetProfilerWindow();
	if (Wnd.IsValid())
	{
		TSharedPtr<STimingView> TimingView = Wnd->GetTimingView();
		if (TimingView.IsValid())
		{
			TSharedPtr<FThreadTimingSharedState> ThreadTimingSharedState = TimingView->GetThreadTimingSharedState();
			if (ThreadTimingSharedState.IsValid())
			{
				bIsOldGpu1TrackVisible = ThreadTimingSharedState->IsOldGpu1TrackVisible();
				bIsOldGpu2TrackVisible = ThreadTimingSharedState->IsOldGpu2TrackVisible();
				ThreadTimingSharedState->GetVisibleGpuQueues(GpuQueues);
				ThreadTimingSharedState->GetVisibleCpuThreads(CpuThreads);
			}
		}
	}

	return new FTimerButterflyAggregationWorker(InSession, GetIntervalStartTime(), GetIntervalEndTime(), bIsOldGpu1TrackVisible, bIsOldGpu2TrackVisible, GpuQueues, CpuThreads);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TraceServices::ITimingProfilerButterfly* FTimerButterflyAggregator::GetResultButterfly() const
{
	// It can only be called from OnFinishedCallback.
	check(IsFinished());

	FTimerButterflyAggregationWorker* Worker = (FTimerButterflyAggregationWorker*)GetWorker();
	check(Worker != nullptr);

	return Worker->GetResultButterfly();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimerButterflyAggregator::ResetResults()
{
	// It can only be called from OnFinishedCallback.
	check(IsFinished());

	FTimerButterflyAggregationWorker* Worker = (FTimerButterflyAggregationWorker*)GetWorker();
	check(Worker != nullptr);

	Worker->ResetResults();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
