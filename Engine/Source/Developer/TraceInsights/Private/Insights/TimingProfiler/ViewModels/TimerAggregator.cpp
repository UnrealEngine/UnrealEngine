// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimerAggregator.h"

// TraceInsights
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"
#include "Insights/TimingProfiler/Widgets/STimingProfilerWindow.h"
#include "Insights/Widgets/STimingView.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimerAggregationWorker
////////////////////////////////////////////////////////////////////////////////////////////////////

class FTimerAggregationWorker : public IStatsAggregationWorker
{
public:
	FTimerAggregationWorker(TSharedPtr<const TraceServices::IAnalysisSession> InSession,
							double InStartTime, double InEndTime,
							bool bInIncludeOldGpu1,
							bool bInIncludeOldGpu2,
							const TSet<uint32>& InGpuQueues,
							const TSet<uint32>& InCpuThreads,
							ETraceFrameType InFrameType)
		: Session(InSession)
		, StartTime(InStartTime)
		, EndTime(InEndTime)
		, bIncludeOldGpu1(bInIncludeOldGpu1)
		, bIncludeOldGpu2(bInIncludeOldGpu2)
		, GpuQueues(InGpuQueues)
		, CpuThreads(InCpuThreads)
		, FrameType(InFrameType)
		, ResultTable()
	{
	}

	virtual ~FTimerAggregationWorker() {}

	virtual void DoWork(TSharedPtr<TraceServices::FCancellationToken> CancellationToken) override;

	TraceServices::ITable<TraceServices::FTimingProfilerAggregatedStats>* GetResultTable() const { return ResultTable.Get(); }
	void ResetResults() { ResultTable.Reset(); }

private:
	TSharedPtr<const TraceServices::IAnalysisSession> Session;
	double StartTime;
	double EndTime;
	bool bIncludeOldGpu1;
	bool bIncludeOldGpu2;
	TSet<uint32> GpuQueues;
	TSet<uint32> CpuThreads;
	ETraceFrameType FrameType;
	TUniquePtr<TraceServices::ITable<TraceServices::FTimingProfilerAggregatedStats>> ResultTable;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimerAggregationWorker::DoWork(TSharedPtr<TraceServices::FCancellationToken> CancellationToken)
{
	if (Session.IsValid() && TraceServices::ReadTimingProfilerProvider(*Session.Get()))
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
		const TraceServices::ITimingProfilerProvider& TimingProfilerProvider = *TraceServices::ReadTimingProfilerProvider(*Session.Get());

		TraceServices::FCreateAggregationParams Params;
		Params.IntervalStart = StartTime;
		Params.IntervalEnd = EndTime;
		Params.bIncludeOldGpu1 = bIncludeOldGpu1;
		Params.bIncludeOldGpu2 = bIncludeOldGpu2;
		Params.GpuQueueFilter = [this](uint32 QueueId) { return GpuQueues.Contains(QueueId); };
		Params.CpuThreadFilter = [this](uint32 ThreadId) { return CpuThreads.Contains(ThreadId); };
		Params.FrameType = FrameType;
		Params.CancellationToken = CancellationToken;

		ResultTable.Reset(TimingProfilerProvider.CreateAggregation(Params));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimerAggregator
////////////////////////////////////////////////////////////////////////////////////////////////////

IStatsAggregationWorker* FTimerAggregator::CreateWorker(TSharedPtr<const TraceServices::IAnalysisSession> InSession)
{
	bool bOldGpu1TrackVisible = false;
	bool bOldGpu2TrackVisible = false;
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
				bOldGpu1TrackVisible = ThreadTimingSharedState->IsOldGpu1TrackVisible();
				bOldGpu2TrackVisible = ThreadTimingSharedState->IsOldGpu2TrackVisible();
				ThreadTimingSharedState->GetVisibleGpuQueues(GpuQueues);
				ThreadTimingSharedState->GetVisibleCpuThreads(CpuThreads);
			}
		}
	}

	return new FTimerAggregationWorker(InSession, GetIntervalStartTime(), GetIntervalEndTime(), bOldGpu1TrackVisible, bOldGpu2TrackVisible, GpuQueues, CpuThreads, FrameType);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TraceServices::ITable<TraceServices::FTimingProfilerAggregatedStats>* FTimerAggregator::GetResultTable() const
{
	// It can only be called from OnFinishedCallback.
	check(IsFinished());

	FTimerAggregationWorker* Worker = (FTimerAggregationWorker*)GetWorker();
	check(Worker != nullptr);

	return Worker->GetResultTable();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimerAggregator::ResetResults()
{
	// It can only be called from OnFinishedCallback.
	check(IsFinished());

	FTimerAggregationWorker* Worker = (FTimerAggregationWorker*)GetWorker();
	check(Worker != nullptr);

	Worker->ResetResults();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
