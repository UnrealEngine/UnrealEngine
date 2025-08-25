// Copyright Epic Games, Inc. All Rights Reserved.

#include "HitchVisualizationViewModel.h"

#include "Timecode/Visualization/Drawing/ScrubRangeToScreen.h"
#include "Timecode/Visualization/Drawing/VisualizationDrawingUtils.h"
#include "Timecode/Visualization/TakeRecorderHitchVisualizationSettings.h"
#include "Widgets/SToolTip.h"

namespace UE::TakeRecorder
{
namespace Private
{
static FHitchHoverInfo CombineHoverInfos(const FHitchHoverInfo& InFirst, const FHitchHoverInfo& InSecond)
{
	// *Technically* both options could be set but that should not be the case because the mouse is only under a single location.
	// Even if they differed, we wouldn't care... it's just visual.
	return
	{
		InFirst.SkippedMarkerIndex ? InFirst.SkippedMarkerIndex : InSecond.SkippedMarkerIndex,
		InFirst.RepeatedMarkerIndex ? InFirst.RepeatedMarkerIndex : InSecond.RepeatedMarkerIndex,
		InFirst.CatchupTimeIndex ? InFirst.CatchupTimeIndex : InSecond.CatchupTimeIndex,
	};
}
}
	
UE_SEQUENCER_DEFINE_CASTABLE(FHitchVisualizationViewModel);

int32 FHitchVisualizationViewModel::OnPaintTimeSliderOverlay(
	const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle
	)
{
	if (!CanPaint())
	{
		TooltipShowerHack.ClearTooltip();
		return LayerId;
	}
	
	UTakeRecorderHitchVisualizationSettings* Settings = UTakeRecorderHitchVisualizationSettings::Get();
	UpdateHoverState_TimeSlider(Args, AllottedGeometry, Settings->GetFlagsForUI());
	return DrawTimeSliderArea(
		HitchData, TimeSliderHoverInfo,
		MakeScrubRangeToScreen(AllottedGeometry), AllottedGeometry, OutDrawElements, LayerId, Settings->GetFlagsForUI()
		);
}

int32 FHitchVisualizationViewModel::OnPaintTrackAreaOverlay(
	const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle
	)
{
	if (!CanPaint())
	{
		return LayerId;
	}
	
	UTakeRecorderHitchVisualizationSettings* Settings = UTakeRecorderHitchVisualizationSettings::Get();
	return DrawTrackArea(
		HitchData, TimeSliderHoverInfo,
		MakeScrubRangeToScreen(AllottedGeometry), AllottedGeometry, OutDrawElements, LayerId, Settings->GetFlagsForUI()
		);
}

	
void FHitchVisualizationViewModel::UpdateHoverState_TimeSlider(
	const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, EHitchDrawFlags InFlags
	)
{
	// Don't draw the UI as hovered while the user is dragging the time slider.
	const bool bCanHover = FSlateApplication::Get().GetPressedMouseButtons().IsEmpty();
	if (bCanHover)
	{
		// InAllottedGeometry is in paint space. Mouse operations, etc. need to be done in tick space.
		// The difference is that in paint space everything is shifted by GetWindowToDesktopTransform... so we need to undo that shift.
		FGeometry TickSpaceGeometry = InAllottedGeometry;
		TickSpaceGeometry.AppendTransform(FSlateLayoutTransform(InArgs.GetWindowToDesktopTransform()));
		
		TimeSliderHoverInfo = ComputeHoverStateForTimeSliderArea(
				FSlateApplication::Get().GetCursorPos(), HitchData, MakeScrubRangeToScreen(TickSpaceGeometry), TickSpaceGeometry, InFlags
			);
	}
	else
	{
		TimeSliderHoverInfo.Reset();
	}

	// As we're manually managing the tooltip state, reevaluate whether it should be shown based off of our new hover state.
	TooltipShowerHack.UpdateTooltipState(HitchData, TimeSliderHoverInfo);
}

FScrubRangeToScreen FHitchVisualizationViewModel::MakeScrubRangeToScreen(const FGeometry& AllottedGeometry) const
{
	const TSharedPtr<ISequencer> SequencerPin = WeakOwningSequencer.Pin();
	return FScrubRangeToScreen(SequencerPin->GetFocusedTickResolution(), SequencerPin->GetViewRange(), AllottedGeometry.Size);
}
}
