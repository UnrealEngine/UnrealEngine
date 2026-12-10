// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TimingViewServices.h"

#include "ProfilingDebugging/MiscTrace.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/InsightsSettings.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

void LoadTimingViewSettings(SBaseTimingView::FSettings& OutSettings)
{
	const FInsightsSettings& Settings = FInsightsManager::Get()->GetSettings();
	OutSettings.DefaultZoomLevel = Settings.GetDefaultZoomLevel();
	OutSettings.bAutoHideEmptyTracks = Settings.IsAutoHideEmptyTracksEnabled();
	OutSettings.bAllowPanningOnScreenEdges = Settings.IsPanningOnScreenEdgesEnabled();
	OutSettings.bSmoothZooming = Settings.IsSmoothZoomingEnabled();
	OutSettings.bAutoScroll = Settings.IsAutoScrollEnabled();
	OutSettings.AutoScrollFrameAlignment = Settings.GetAutoScrollFrameAlignment();
	OutSettings.AutoScrollViewportOffsetPercent = Settings.GetAutoScrollViewportOffsetPercent();
	OutSettings.AutoScrollMinDelay = Settings.GetAutoScrollMinDelay();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveTimingViewSetting(SBaseTimingView::ESetting Setting, const SBaseTimingView::FSettings& Settings)
{
	using ESetting = SBaseTimingView::ESetting;

	FInsightsSettings& InsightsSettings = FInsightsManager::Get()->GetSettings();
	switch (Setting)
	{
	case ESetting::AutoHideEmptyTracks:
		InsightsSettings.SetAndSaveAutoHideEmptyTracks(Settings.bAutoHideEmptyTracks);
		break;
	case ESetting::AllowPanningOnScreenEdges:
		InsightsSettings.SetAndSavePanningOnScreenEdges(Settings.bAllowPanningOnScreenEdges);
		break;
	case ESetting::SmoothZooming:
		InsightsSettings.SetAndSaveSmoothZooming(Settings.bSmoothZooming);
		break;
	case ESetting::AutoScroll:
		InsightsSettings.SetAndSaveAutoScroll(Settings.bAutoScroll);
		break;
	case ESetting::AutoScrollFrameAlignment:
		InsightsSettings.SetAndSaveAutoScrollFrameAlignment(Settings.AutoScrollFrameAlignment);
		break;
	case ESetting::AutoScrollViewportOffsetPercent:
		InsightsSettings.SetAndSaveAutoScrollViewportOffsetPercent(Settings.AutoScrollViewportOffsetPercent);
		break;
	case ESetting::AutoScrollMinDelay:
		InsightsSettings.SetAndSaveAutoScrollMinDelay(Settings.AutoScrollMinDelay);
		break;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

double AlignAutoScrollStartTimeToFrame(const FTimingTrackViewport& Viewport, int32 FrameAlignment, double ViewportOffsetPercent, double DefaultStartTime)
{
	if (FrameAlignment < 0)
	{
		return DefaultStartTime;
	}

	double MinStartTime = DefaultStartTime;

	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	if (Session.IsValid())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
		const TraceServices::IFrameProvider& FramesProvider = TraceServices::ReadFrameProvider(*Session.Get());

		const ETraceFrameType FrameTpe = static_cast<ETraceFrameType>(FrameAlignment);
		const uint64 FrameCount = FramesProvider.GetFrameCount(FrameTpe);

		if (FrameCount > 0)
		{
			const double ViewportDuration = Viewport.GetEndTime() - Viewport.GetStartTime(); // width of the viewport in [seconds]
			const double AutoScrollViewportOffsetTime = ViewportDuration * ViewportOffsetPercent;

			// Search the last frame with EndTime <= SessionTime.
			uint64 FrameIndex = FrameCount;
			while (FrameIndex > 0)
			{
				const TraceServices::FFrame* FramePtr = FramesProvider.GetFrame(FrameTpe, --FrameIndex);
				if (FramePtr && FramePtr->EndTime <= Viewport.GetMaxValidTime())
				{
					// Align the start time of the frame with the right side of the viewport.
					MinStartTime = FramePtr->EndTime - ViewportDuration + AutoScrollViewportOffsetTime;
					break;
				}
			}

			// Get the frame at the center of the viewport.
			TraceServices::FFrame Frame;
			const double ViewportCenter = MinStartTime + ViewportDuration / 2;
			if (FramesProvider.GetFrameFromTime(FrameTpe, ViewportCenter, Frame))
			{
				if (Frame.EndTime > ViewportCenter)
				{
					// Align the start time of the frame with the center of the viewport.
					MinStartTime = Frame.StartTime - ViewportDuration / 2;
				}
			}
		}
	}

	return MinStartTime;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void LoadTimingViewGoToTimeSettings(SBaseTimingView::FGoToTimeSettings& OutSettings)
{
	const FInsightsSettings& Settings = FInsightsManager::GetSettings();
	OutSettings.Time = Settings.GetGoToTimeTime();
	OutSettings.bSelectTimeRange = Settings.IsGoToTimeSelectTimeRangeEnabled();
	OutSettings.bZoomTimingView = Settings.IsGoToTimeZoomTimingViewEnabled();
	OutSettings.TimeRangeDuration = Settings.GetGoToTimeTimeRangeDuration();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveTimingViewGoToTimeSettings(const SBaseTimingView::FGoToTimeSettings& Settings)
{
	FInsightsSettings& MutableSettings = FInsightsManager::GetSettings();
	MutableSettings.SetGoToTimeTime(Settings.Time);
	MutableSettings.SetGoToTimeSelectTimeRange(Settings.bSelectTimeRange);
	MutableSettings.SetGoToTimeZoomTimingView(Settings.bZoomTimingView);
	MutableSettings.SetGoToTimeTimeRangeDuration(Settings.TimeRangeDuration);
	MutableSettings.SaveToConfig();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
