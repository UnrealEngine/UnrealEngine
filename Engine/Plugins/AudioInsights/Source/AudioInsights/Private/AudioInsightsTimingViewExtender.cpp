// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioInsightsTimingViewExtender.h"

#include "AudioInsightsTraceModule.h"
#include "Insights/ITimingViewSession.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Audio::Insights
{
	void FAudioInsightsTimingViewExtender::OnBeginSession(UE::Insights::Timing::ITimingViewSession& InSession)
	{
		if (TimingView == nullptr)
		{
			TimingView = &InSession;
		}

		SystemControllingTime.Reset();

		InSession.OnTimeMarkerChanged().AddRaw(this, &FAudioInsightsTimingViewExtender::OnTimeMarkerChanged);
	}

	void FAudioInsightsTimingViewExtender::OnEndSession(UE::Insights::Timing::ITimingViewSession& InSession)
	{
		InSession.OnTimeMarkerChanged().RemoveAll(this);

		TimingView = nullptr;
	}

	void FAudioInsightsTimingViewExtender::Tick(UE::Insights::Timing::ITimingViewSession& InSession, const TraceServices::IAnalysisSession& InAnalysisSession)
	{
		AnalysisSession = &InAnalysisSession;

		{
			TraceServices::FAnalysisSessionReadScope SessionReadScope(InAnalysisSession);
			TraceDurationSeconds = InAnalysisSession.GetDurationSeconds();
		}
	}

	void FAudioInsightsTimingViewExtender::ResumeTimeMarker()
	{
		SystemControllingTime.Reset();

		// Prevent re-triggering broadcast when we're already resumed
		if (CacheAndProcessMessageStatus == ECacheAndProcess::Latest)
		{
			return;
		}

		CacheAndProcessMessageStatus = ECacheAndProcess::Latest;

		OnTimeControlMethodReset.Broadcast();
	}

	void FAudioInsightsTimingViewExtender::StopProcessingNewMessages()
	{
		CacheAndProcessMessageStatus = ECacheAndProcess::CacheLatestNoProcess;
	}

	void FAudioInsightsTimingViewExtender::StopCachingAndProcessingNewMessages()
	{
		CacheAndProcessMessageStatus = ECacheAndProcess::None;
	}

	TRange<double> FAudioInsightsTimingViewExtender::GetPlottingRange() const 
	{
		return PlottingRange;
	}

	double FAudioInsightsTimingViewExtender::GetCurrentTraceDurationSeconds() const
	{
		return TraceDurationSeconds;
	}

	void FAudioInsightsTimingViewExtender::PauseTimeMarker(const double InTimestamp, const ESystemControllingTimeMarker InControllingSystem, TOptional<TRange<double>> InPlottingRange /*= TOptional<TRange<double>>()*/)
	{
		SystemControllingTime = InControllingSystem;
		bUserInputDetected = true;

		if (InPlottingRange.IsSet())
		{
			PlottingRange = InPlottingRange.GetValue();
		}
		else
		{
			PlottingRange = TRange<double>(InTimestamp - MaxPlottingHistorySeconds, InTimestamp);
		}

		// If you set the time marker on the TimingView, it will Broadcast OnTimingViewTimeMarkerChanged. Otherwise we gotta do it ourselves.
		if (TimingView != nullptr)
		{
			TimingView->SetAndCenterOnTimeMarker(InTimestamp);
		}
		else
		{
			OnTimingViewTimeMarkerChanged.Broadcast(InTimestamp);
		}
	}

	void FAudioInsightsTimingViewExtender::BindToTraceModule(FTraceModule& InTraceModule)
	{
		OnAnalysisStartingHandle = InTraceModule.OnAnalysisStarting.AddRaw(this, &FAudioInsightsTimingViewExtender::OnAnalysisStarting);
	}

	void FAudioInsightsTimingViewExtender::UnbindFromTraceModule(FTraceModule& InTraceModule)
	{
		if (OnAnalysisStartingHandle.IsValid())
		{
			InTraceModule.OnAnalysisStarting.Remove(OnAnalysisStartingHandle);
			OnAnalysisStartingHandle.Reset();
		}
	}

	void FAudioInsightsTimingViewExtender::OnAnalysisStarting(const double Timestamp)
	{
		ResumeTimeMarker();
	}

	void FAudioInsightsTimingViewExtender::OnTimeMarkerChanged(UE::Insights::Timing::ETimeChangedFlags InFlags, double InTimeMarker)
	{
		if (AnalysisSession == nullptr)
		{
			bUserInputDetected = false;
			return;
		}
		
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

		const bool bIsValidTime = InTimeMarker >= 0.0 && InTimeMarker <= AnalysisSession->GetDurationSeconds();
		if (bIsValidTime)
		{
			if (!bUserInputDetected)
			{
				SystemControllingTime = ESystemControllingTimeMarker::External;
				PlottingRange = TRange<double>(InTimeMarker - MaxPlottingHistorySeconds, InTimeMarker);
			}

			OnTimingViewTimeMarkerChanged.Broadcast(InTimeMarker);
		}
		else
		{
			SystemControllingTime.Reset();
		}

		bUserInputDetected = false;
	}
} // namespace UE::Audio::Insights
