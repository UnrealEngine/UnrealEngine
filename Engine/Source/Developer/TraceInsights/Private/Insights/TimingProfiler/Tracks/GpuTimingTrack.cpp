// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GpuTimingTrack.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TimingViewDrawHelper.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::GpuTimingTrack"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FGpuTimingTrack, FGpuQueueTimingTrack, FGpuFencesTimingTrack
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FGpuTimingTrack)
INSIGHTS_IMPLEMENT_RTTI(FGpuQueueTimingTrack)
INSIGHTS_IMPLEMENT_RTTI(FGpuFencesTimingTrack)

////////////////////////////////////////////////////////////////////////////////////////////////////
// FGpuQueueWorkTimingTrack
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FGpuQueueWorkTimingTrack)

////////////////////////////////////////////////////////////////////////////////////////////////////

FGpuQueueWorkTimingTrack::FGpuQueueWorkTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex, uint32 InQueueId)
	: FThreadTimingTrackImpl(InSharedState, InName, nullptr, InTimelineIndex, InQueueId)
	, BusyDrawState(MakeShared<FTimingEventsTrackDrawState>())
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGpuQueueWorkTimingTrack::Reset()
{
	BusyDrawState->Reset();

	FThreadTimingTrackImpl::Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGpuQueueWorkTimingTrack::BuildDrawState(ITimingEventsTrackDrawStateBuilder& Builder, const ITimingTrackUpdateContext& Context)
{
	FThreadTimingTrackImpl::BuildDrawState(Builder, Context);

	const FTimingTrackViewport& Viewport = Context.GetViewport();
	FTimingEventsTrackDrawStateBuilder BusyBuilder(*BusyDrawState, Viewport, Context.GetGeometry().Scale);

	ReadTimers(
		[this, &BusyBuilder, &Viewport]
		(const TraceServices::ITimingProfilerProvider& /*TimingProfilerProvider*/, const TraceServices::ITimingProfilerTimerReader& TimerReader)
		{
			ReadTimeline(
				[&BusyBuilder, &Viewport, &TimerReader]
				(const TraceServices::ITimingProfilerProvider::Timeline& Timeline)
				{
					// The queue is stalled on a fence during GpuWait. The timer name is set by FGpuProfilerAnalyzer.
					if (FTimingEventsTrack::bUseDownSampling)
					{
						const double SecondsPerPixel = 1.0 / Viewport.GetScaleX();
						Timeline.EnumerateEventsDownSampled(Viewport.GetStartTime(), Viewport.GetEndTime(), SecondsPerPixel,
							[&BusyBuilder, &TimerReader]
							(double StartTime, double EndTime, uint32 Depth, const TraceServices::FTimingProfilerEvent& Event)
							{
								const TraceServices::FTimingProfilerTimer* Timer = TimerReader.GetTimer(Event.TimerIndex);
								if (Timer == nullptr || Timer->Name == nullptr || FCString::Strcmp(Timer->Name, TEXT("GpuWait")) != 0)
								{
									BusyBuilder.AddEvent(StartTime, EndTime, Depth, 0xFFFFFFFF, [](float) { return FString(); });
								}
								return TraceServices::EEventEnumerate::Continue;
							}
						);
					}
					else
					{
						Timeline.EnumerateEvents(Viewport.GetStartTime(), Viewport.GetEndTime(),
							[&BusyBuilder, &TimerReader]
							(double StartTime, double EndTime, uint32 Depth, const TraceServices::FTimingProfilerEvent& Event)
							{
								const TraceServices::FTimingProfilerTimer* Timer = TimerReader.GetTimer(Event.TimerIndex);
								if (Timer == nullptr || Timer->Name == nullptr || FCString::Strcmp(Timer->Name, TEXT("GpuWait")) != 0)
								{
									BusyBuilder.AddEvent(StartTime, EndTime, Depth, 0xFFFFFFFF, [](float) { return FString(); });
								}
								return TraceServices::EEventEnumerate::Continue;
							}
						);
					}
				}
			); // ReadTimeline
		}
	); // ReadTimers

	BusyBuilder.Flush();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGpuQueueWorkTimingTrack::Draw(const ITimingTrackDrawContext& Context) const
{
	DrawLineEvents(Context, 1.0f);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGpuQueueWorkTimingTrack::DrawLineEvents(const ITimingTrackDrawContext& Context, const float OffsetY) const
{
	const FTimingViewDrawHelper& Helper = *static_cast<const FTimingViewDrawHelper*>(&Context.GetHelper());

	if ((Context.GetEventFilter().IsValid() && Context.GetEventFilter()->FilterTrack(*this)) || HasCustomFilter())
	{
		Helper.DrawFadedLineEvents(GetDrawState(), *this, OffsetY, 0.1f);

		if (UpdateFilteredDrawStateOpacity())
		{
			Helper.DrawLineEvents(GetFilteredDrawState(), *this, OffsetY);
		}
		else
		{
			Helper.DrawFadedLineEvents(GetFilteredDrawState(), *this, OffsetY, GetFilteredDrawStateOpacity());
		}
	}
	else
	{
		Helper.DrawLineEvents(GetDrawState(), *this, OffsetY);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGpuQueueWorkTimingTrack::PostDraw(const ITimingTrackDrawContext& Context) const
{
	const bool bAreOverlaysVisible = GetSharedState().AreOverlaysVisibleInGpuQueueTracks();
	const bool bAreExtendedLinesVisible = GetSharedState().AreExtendedLinesVisibleInGpuQueueTracks();

	if (bAreOverlaysVisible || bAreExtendedLinesVisible)
	{
		float LineY1 = 0.0f;
		float LineY2 = 0.0f;
		ETimingTrackLocation LocalLocation = ETimingTrackLocation::None;
		TSharedPtr<FBaseTimingTrack> LocalParentTrack = GetParentTrack().Pin();
		if (LocalParentTrack)
		{
			LineY1 = LocalParentTrack->GetPosY();
			LineY2 = LineY1 + LocalParentTrack->GetHeight();
			LocalLocation = LocalParentTrack->GetLocation();
		}
		else
		{
			LineY1 = GetPosY();
			LineY2 = LineY1 + GetHeight();
			LocalLocation = GetLocation();
		}

		ClampTrackExtentToViewport(Context.GetViewport(), LocalLocation, LineY1, LineY2);

		const float LineH = LineY2 - LineY1;
		if (LineH > 0.0f)
		{
			const FTimingViewDrawHelper& Helper = *static_cast<const FTimingViewDrawHelper*>(&Context.GetHelper());
			Helper.DrawContextSwitchMarkers(GetDrawState(), LineY1, LineH, 0.25f, false, bAreExtendedLinesVisible);
			Helper.DrawContextSwitchMarkers(*BusyDrawState, LineY1, LineH, 0.25f, bAreOverlaysVisible, false);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FGpuFencesTrackBuilder
////////////////////////////////////////////////////////////////////////////////////////////////////

void FGpuFencesTrackBuilder::AddFence(double Timestamp, TraceServices::EGpuFenceType Type, const TCHAR* Text)
{
	constexpr FLinearColor SignalFenceColor = MakeTimePointColor(0x3A9C7bFF); // Light Blue
	constexpr FLinearColor WaitFenceColor = MakeTimePointColor(0xFFDC1AFF); // Yellow

	AddTimePoint(Timestamp, Type == TraceServices::EGpuFenceType::SignalFence ? SignalFenceColor : WaitFenceColor);

	// Assigned after AddTimePoint: the flush that call may trigger labels the previous fence's box.
	PendingText = Text;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FGpuFencesTimingTrack
////////////////////////////////////////////////////////////////////////////////////////////////////

FGpuFencesTimingTrack::FGpuFencesTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InQueueId)
	: FTimePointsTrack(InSharedState, InName, 0, InQueueId)
{
}

bool FGpuFencesTimingTrack::AreLinesExtended(const FTimingTrackViewport& Viewport) const
{
	constexpr double MaxViewportSizeForExtendedLines = 3.0;
	return GetSharedState().AreGpuFencesTracksVisible() &&
		GetSharedState().AreGpuFencesExtendedLinesVisible() &&
		Viewport.GetDuration() < MaxViewportSizeForExtendedLines;
}

void FGpuFencesTimingTrack::PreUpdate(const ITimingTrackUpdateContext& Context)
{
	const FTimingTrackViewport& Viewport = Context.GetViewport();
	if (IsDirty() || Viewport.IsHorizontalViewportDirty())
	{
		ClearDirtyFlag();

		TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
		if (Session.IsValid())
		{
			const TraceServices::ITimingProfilerProvider* TimingProfilerProvider = TraceServices::ReadTimingProfilerProvider(*Session.Get());
			if (TimingProfilerProvider)
			{
				TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

				FGpuFencesTrackBuilder Builder(*this, Viewport, Context.GetGeometry().Scale);

				TimingProfilerProvider->EnumerateGpuFences(GetThreadId(), Viewport.GetStartTime(), Viewport.GetEndTime(),
					[&Builder](const TraceServices::FGpuFenceWrapper& Fence)
					{
						using namespace TraceServices;

						if (Fence.FenceType == EGpuFenceType::SignalFence)
						{
							const FGpuSignalFence* SignalFence = Fence.Fence.Get<const FGpuSignalFence*>();
							TCHAR Name[32];
							FCString::Sprintf(Name, TEXT("%ld"), SignalFence->Value);
							Builder.AddFence(SignalFence->Timestamp, EGpuFenceType::SignalFence, Name);
						}
						else if (Fence.FenceType == EGpuFenceType::WaitFence)
						{
							const FGpuWaitFence* WaitFence = Fence.Fence.Get<const FGpuWaitFence*>();
							TCHAR Name[32];
							FCString::Sprintf(Name, TEXT("%ld"), WaitFence->Value);
							Builder.AddFence(WaitFence->Timestamp, EGpuFenceType::WaitFence, Name);
						}

						return TraceServices::EEnumerateResult::Continue;
					});

				Builder.Flush();
			}
		}

		SetNumLanes(Boxes.Num() ? 1 : 0);
	}

	UpdateTrackHeight(Context);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
