// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolableTimelineMarkDragOperation.h"
#include "MVVM/Selection/Selection.h"
#include "Sequencer.h"
#include "ToolableTimeline/MouseInputData.h"

namespace UE::Sequencer::ToolableTimeline
{

FToolableTimelineMarkDragOperation::FToolableTimelineMarkDragOperation(const FMouseInputData& InMouseInput
	, const TRange<double>& InViewRange, const int32 InHitMarkIndex)
	: FToolableTimelineDragOperation(InMouseInput, InViewRange)
{
	CacheMarks(InMouseInput, InHitMarkIndex);
}

void FToolableTimelineMarkDragOperation::UpdateDrag(const FMouseInputData& InMouseInput)
{
	FToolableTimelineDragOperation::UpdateDrag(InMouseInput);

	const TSharedRef<FToolableTimeSliderController> TimeSliderController = InMouseInput.Timeline->GetTimeSliderController();
	const FFrameRate TickResolution = TimeSliderController->GetTickResolution();
	const FFrameRate DisplayRate = TimeSliderController->GetDisplayRate();
	const bool bSnapEnabled = TimeSliderController->IsSnapEnabled();

	Recompute(InMouseInput, TickResolution, DisplayRate, bSnapEnabled);

	for (const TPair<int32, FFrameNumber>& Pair : CurrentTimes)
	{
		TimeSliderController->SetMarkAtFrame(Pair.Key, Pair.Value);
	}
}

void FToolableTimelineMarkDragOperation::ResetDrag()
{
	InitialTimes.Empty();
	CurrentTimes.Empty();
}

void FToolableTimelineMarkDragOperation::CacheMarks(const FMouseInputData& InMouseInput, const int32 InHitMarkIndex)
{
	const TSharedPtr<FSequencer> Sequencer = InMouseInput.Timeline->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencerEditorViewModel> ViewModel = Sequencer->GetViewModel();
	if (!ViewModel.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencerSelection> SequencerSelection = ViewModel->GetSelection();
	if (!SequencerSelection.IsValid())
	{
		return;
	}

	const TSharedRef<FToolableTimeSliderController> TimeSliderController = InMouseInput.Timeline->GetTimeSliderController();
	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = TimeSliderController->GetTimeSliderArgs().MarkedFrames.Get();
	const int32 MarkCount = MarkedFrames.Num();

	InitialTimes.Empty(MarkCount);
	CurrentTimes.Empty(MarkCount);

	bool bAddedAnySelected = false;

	for (const int32 MarkIndex : SequencerSelection->MarkedFrames.GetSelected())
	{
		if (MarkedFrames.IsValidIndex(MarkIndex))
		{
			InitialTimes.Add(MarkIndex, MarkedFrames[MarkIndex].FrameNumber);
			CurrentTimes.Add(MarkIndex, MarkedFrames[MarkIndex].FrameNumber);

			bAddedAnySelected = true;
		}
	}

	if (!bAddedAnySelected && MarkedFrames.IsValidIndex(InHitMarkIndex))
	{
		InitialTimes.Add(InHitMarkIndex, MarkedFrames[InHitMarkIndex].FrameNumber);
		CurrentTimes.Add(InHitMarkIndex, MarkedFrames[InHitMarkIndex].FrameNumber);
	}
}

void FToolableTimelineMarkDragOperation::Recompute(const FMouseInputData& InMouseInput
	, const FFrameRate& InTickResolution, const FFrameRate& InDisplayRate, const bool bInSnapEnabled)
{
	const FFrameTime TotalDeltaTickTime = GetAccumulatedDelta(InMouseInput, bInSnapEnabled);
	//const FFrameTime TotalDeltaTickTime = ComputeTotalDeltaTickTime(InMouseInput.Geometry, InMouseInput.RangeToScreen, InTickResolution);

	for (TPair<int32, FFrameNumber>& Pair : CurrentTimes)
	{
		const int32 MarkIndex = Pair.Key;
		const FFrameNumber* const StartFramePtr = InitialTimes.Find(MarkIndex);
		if (!StartFramePtr)
		{
			continue;
		}

		FFrameTime NewTickTime = FFrameTime(*StartFramePtr) + TotalDeltaTickTime;
		NewTickTime = SnapTime(NewTickTime, InTickResolution, InDisplayRate, bInSnapEnabled);

		Pair.Value = NewTickTime.FrameNumber;
	}
}

} // UE::Sequencer::ToolableTimeline
