// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolableTimelineScrubDragOperation.h"
#include "ToolableTimeline/MouseInputData.h"

namespace UE::Sequencer::ToolableTimeline
{

FToolableTimelineScrubDragOperation::FToolableTimelineScrubDragOperation(const FMouseInputData& InMouseInput
	, const TRange<double>& InViewRange)
	: FToolableTimelineDragOperation(InMouseInput, InViewRange)
{
}

void FToolableTimelineScrubDragOperation::UpdateDrag(const FMouseInputData& InMouseInput)
{
	FToolableTimelineDragOperation::UpdateDrag(InMouseInput);

	const TSharedRef<FToolableTimeSliderController> TimeSliderController = InMouseInput.Timeline->GetTimeSliderController();
	const bool bSnapEnabled = TimeSliderController->IsSnapEnabled();
	const bool bMiddleMouseDown = InMouseInput.PointerEvent.IsMouseButtonDown(EKeys::MiddleMouseButton);

	const FFrameTime CurrentDragTime = GetAccumulatedTickTime(InMouseInput, bSnapEnabled);

	TimeSliderController->CommitScrubPosition(CurrentDragTime, /*bIsScrubbing=*/true, !bMiddleMouseDown);
}

void FToolableTimelineScrubDragOperation::ResetDrag()
{
}

} // UE::Sequencer::ToolableTimeline
