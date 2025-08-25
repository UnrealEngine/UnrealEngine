// Copyright Epic Games, Inc. All Rights Reserved.

#include "HitchTooltipShower.h"

#include "Framework/Application/SlateApplication.h"
#include "ISequencer.h"
#include "Widgets/SToolTip.h"
#include "Internationalization/Text.h"
#include "Timecode/Visualization/HitchAnalysis.h"

#define LOCTEXT_NAMESPACE "FHitchTooltipShower"

namespace UE::TakeRecorder
{
namespace Private
{
static FText MakeHitchVisualizationTooltipText(
	const ISequencer& InSequencer, const FTimecodeHitchData& HitchData, const FHitchHoverInfo& InHoverInfo
	)
{
	const TSharedPtr<INumericTypeInterface<double>> NumericTypeInterface = InSequencer.GetNumericTypeInterface();
	const auto ConvertFrameToText = [&NumericTypeInterface](const FFrameNumber& InTime)
	{
		const FString AsFrameString = ensure(NumericTypeInterface)
			? NumericTypeInterface->ToString(InTime.Value)
			: FString::FromInt(InTime.Value);
		return FText::FromString(AsFrameString);
	};

	if (InHoverInfo.RepeatedMarkerIndex && ensure(HitchData.RepeatedTimecodeMarkers.IsValidIndex(*InHoverInfo.RepeatedMarkerIndex)))
	{
		const FText Fmt = LOCTEXT(
			"RepeatedMarkerFmt",
			"Timecode was repeated at frame {0}.\nActual timecode:{1}\nExpected timecode:{2}"
			);
		const FUnexpectedTimecodeMarker& Data = HitchData.RepeatedTimecodeMarkers[*InHoverInfo.RepeatedMarkerIndex];
		return FText::Format(Fmt,
			ConvertFrameToText(Data.Frame),
			FText::FromString(Data.ActualTimecode.ToString()),
			FText::FromString(Data.ExpectedFrame.ToString())
			);
	}
	
	if (InHoverInfo.SkippedMarkerIndex && ensure(HitchData.SkippedTimecodeMarkers.IsValidIndex(*InHoverInfo.SkippedMarkerIndex)))
	{
		const FText Fmt = LOCTEXT(
			"SkippedMarkerFmt",
			"A frame drop was detected at frame {0}.\nActual timecode:{1}\nExpected timecode:{2}\n\nData may be missing from record."
			);
		const FUnexpectedTimecodeMarker& Data = HitchData.SkippedTimecodeMarkers[*InHoverInfo.SkippedMarkerIndex];
		return FText::Format(Fmt,
			ConvertFrameToText(Data.Frame),
			FText::FromString(Data.ActualTimecode.ToString()),
			FText::FromString(Data.ExpectedFrame.ToString())
			);
	}
	
	if (InHoverInfo.CatchupTimeIndex && ensure(HitchData.CatchupTimes.IsValidIndex(*InHoverInfo.CatchupTimeIndex)))
	{
		const FText Fmt = LOCTEXT(
			"CatchupZoneFmt",
			"Take Recorder was unable to keep up with the target timestep.\n\nData may have been lost or misplotted in this range [{0} - {1}]."
			);
		const FCatchupTimeRange& Data = HitchData.CatchupTimes[*InHoverInfo.CatchupTimeIndex];
		return FText::Format(Fmt, ConvertFrameToText(Data.StartTime), ConvertFrameToText(Data.EndTime));
	}

	return FText::GetEmpty();
}
}
	
FHitchTooltipShower::FTooltipState::FTooltipState(const FHitchHoverInfo& InHoverInfo, const FText& InTooltipText)
	: HoverInfo(InHoverInfo)
	, OurTooltip(SNew(SToolTip)
		.Text(InTooltipText)
		.IsInteractive(true) // We need to set the tooltip as interactive as otherwise the tooltip is immediately hidden next frame via widget search
		.OnSetInteractiveWindowLocation_Lambda([](FVector2D& OutPosition){ OutPosition =  FSlateApplication::Get().GetCursorPos(); })
		)
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	SlateApplication.SpawnToolTip(OurTooltip.ToSharedRef(), SlateApplication.GetCursorPos());
}

FHitchTooltipShower::FTooltipState::~FTooltipState()
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	SlateApplication.CloseToolTip();
}

bool FHitchTooltipShower::CanShowTooltips() const
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	return SlateApplication.GetAllowTooltips() && SlateApplication.GetPressedMouseButtons().IsEmpty();
}
	
void FHitchTooltipShower::UpdateTooltipState(const FTimecodeHitchData& HitchData, const FHitchHoverInfo& InHoverInfo)
{
	const TSharedPtr<ISequencer> SequencerPin = WeakSequencer.Pin();
	if (InHoverInfo && SequencerPin && CanShowTooltips())
	{
		RecreateIfContentChanged(HitchData, InHoverInfo, *SequencerPin);
	}
	else
	{
		TooltipState.Reset();
	}
}
	
void FHitchTooltipShower::RecreateIfContentChanged(const FTimecodeHitchData& HitchData, const FHitchHoverInfo& InHoverInfo, const ISequencer& InSequencer)
{
	const bool bNeedsTooltip = !TooltipState
		|| InHoverInfo != TooltipState->HoverInfo;
	
	if (bNeedsTooltip)
	{
		TooltipState.Emplace(
			InHoverInfo, Private::MakeHitchVisualizationTooltipText(InSequencer, HitchData, InHoverInfo)
		);
	}
}
}

#undef LOCTEXT_NAMESPACE