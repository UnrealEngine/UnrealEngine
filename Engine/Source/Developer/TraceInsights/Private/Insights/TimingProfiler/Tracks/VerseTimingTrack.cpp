// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTimingTrack.h"

// TraceInsightsCore
#include "InsightsCore/Common/TimeUtils.h"
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TooltipDrawState.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::VerseTimingTrack"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FVerseTimingTrack
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FVerseTimingTrack)

////////////////////////////////////////////////////////////////////////////////////////////////////

void FVerseTimingTrack::PreUpdate(const ITimingTrackUpdateContext& Context)
{
	// Read before the base class rebuilds the draw state, so a mode change applies on the same update.
	VerseTimerNameMode = FInsightsManager::Get()->GetSettings().GetVerseTimerNameDisplayMode();

	FThreadTimingTrackImpl::PreUpdate(Context);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FStringView FVerseTimingTrack::GetTimerDisplayName(const TraceServices::FTimingProfilerTimer& Timer) const
{
	if (Timer.Name == nullptr)
	{
		return FStringView();
	}

	return GetVerseTimerDisplayName(Timer.Name, VerseTimerNameMode);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FVerseTimingTrack::PreInitTooltip(FTooltipDrawState& InOutTooltip, const TraceServices::FTimingProfilerTimer& Timer) const
{
	// The scope path is dropped from the title in the shortened modes, so surface it here.
	FVerseNameParts NameParts;
	if (VerseTimerNameMode != EVerseTimerNameDisplayMode::Full &&
		Timer.Name != nullptr &&
		SplitQualifiedVerseName(Timer.Name, NameParts))
	{
		InOutTooltip.AddNameValueTextLine(TEXTVIEW("Verse Path:"), NameParts.ScopePath);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FVerseSamplePointsTrackBuilder
////////////////////////////////////////////////////////////////////////////////////////////////////

void FVerseSamplePointsTrackBuilder::AddSamplePoint(double Time, TraceServices::EVerseSampleType Type)
{
	constexpr FLinearColor BytecodeSampleColor = MakeTimePointColor(0x7FD65CFF); // Green
	constexpr FLinearColor NativeSampleColor = MakeTimePointColor(0xFFA24BFF); // Orange

	AddTimePoint(Time, Type == TraceServices::EVerseSampleType::Bytecode ? BytecodeSampleColor : NativeSampleColor);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FString FVerseSamplePointsTrackBuilder::MakeLabel(double NextPointTime) const
{
	if (NextPointTime < 0.0)
	{
		return FString();
	}

	return FormatTimeMs(NextPointTime - GetLastPointTime(), 3, true);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FVerseSamplePointsTimingTrack
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FVerseSamplePointsTimingTrack)

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FVerseSamplePointsTimingTrack::AreLinesExtended(const FTimingTrackViewport& Viewport) const
{
	constexpr double MaxViewportSizeForExtendedLines = 0.5;
	return GetSharedState().AreVerseSamplePointsExtendedLinesVisible() &&
		Viewport.GetDuration() < MaxViewportSizeForExtendedLines;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FVerseSamplePointsTimingTrack::PreUpdate(const ITimingTrackUpdateContext& Context)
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

				FVerseSamplePointsTrackBuilder Builder(*this, Viewport, Context.GetGeometry().Scale);

				// Look one sample point past the viewport, to measure the gap after the last visible one.
				const double ViewportEndTime = Viewport.GetEndTime();
				double NextSampleTime = -1.0;

				TimingProfilerProvider->EnumerateVerseSamplePoints(Viewport.GetStartTime(), Viewport.GetMaxValidTime(),
					[&Builder, &NextSampleTime, ViewportEndTime](const TraceServices::FVerseSamplePoint& SamplePoint)
					{
						if (SamplePoint.Time > ViewportEndTime)
						{
							NextSampleTime = SamplePoint.Time;
							return TraceServices::EEnumerateResult::Stop;
						}

						Builder.AddSamplePoint(SamplePoint.Time, SamplePoint.Type);
						return TraceServices::EEnumerateResult::Continue;
					});

				Builder.Flush(NextSampleTime);
			}
		}

		SetNumLanes(Boxes.Num() ? 1 : 0);
	}

	UpdateTrackHeight(Context);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
