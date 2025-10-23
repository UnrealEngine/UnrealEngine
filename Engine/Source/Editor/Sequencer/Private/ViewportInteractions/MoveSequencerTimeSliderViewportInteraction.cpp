// Copyright Epic Games, Inc. All Rights Reserved.


#include "MoveSequencerTimeSliderViewportInteraction.h"

#include "AnimatedRange.h"
#include "ISequencer.h"
#include "SequencerCommands.h"
#include "SequencerEdMode.h"
#include "EditorViewportClient.h"

UMoveSequencerTimeSliderViewportInteraction::UMoveSequencerTimeSliderViewportInteraction()
{
	if (ensure(ViewportClickDragBehavior.IsValid()))
	{
		ViewportClickDragBehavior->SetDefaultPriority(FInputCapturePriority::DEFAULT_TOOL_PRIORITY);
		ViewportClickDragBehavior->SetDragConfirmedPriority(FInputCapturePriority::DEFAULT_TOOL_PRIORITY);
	
		ViewportClickDragBehavior->SetTriggerMode(UViewportClickDragBehavior::ETriggerMode::Down);
		ViewportClickDragBehavior->SetModifierMode(UViewportClickDragBehavior::EModifierMode::Continuous);
		ViewportClickDragBehavior->SetRequireAllButtons(false);
	
		ViewportClickDragBehavior->EnableButton(EKeys::LeftMouseButton);
		ViewportClickDragBehavior->EnableButton(EKeys::RightMouseButton);
		ViewportClickDragBehavior->EnableButton(EKeys::MiddleMouseButton);
	}
}


bool UMoveSequencerTimeSliderViewportInteraction::CanBeActivated(const FInputDeviceState& InInputDeviceState) const
{
	if (EdMode)
	{
		if (FEditorViewportClient* Client = GetEditorViewportClient())
		{
			if (EdMode->IsPressingMoveTimeSlider(Client->Viewport))
			{
				return true;
			}
		}
	}
	return false;
}

FInputRayHit UMoveSequencerTimeSliderViewportInteraction::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	return FInputRayHit(TNumericLimits<double>::Max());
}

void UMoveSequencerTimeSliderViewportInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	Super::OnDragStart(InDragStartPos);
	
	if (!EdMode)
	{
		return;
	}

	if (TSharedPtr<ISequencer> Sequencer = EdMode->GetFirstActiveSequencer())
	{
		NextPlayerStatus = Sequencer->GetPlaybackStatus() == EMovieScenePlayerStatus::Playing
			? EMovieScenePlayerStatus::Playing
			: EMovieScenePlayerStatus::Stopped;
	
		Sequencer->SetPlaybackStatus(EMovieScenePlayerStatus::Scrubbing);
		Sequencer->OnBeginScrubbingEvent().Broadcast();
		
		AccumulatedChange = 0.0f;
		StartingFrame = Sequencer->GetLocalTime().Time;
	}
}

void UMoveSequencerTimeSliderViewportInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	FEditorViewportClient* Client = GetEditorViewportClient();
	if (!Client)
	{
		return;
	}
	
	if (!EdMode)
	{
		return;
	}

	const TSharedPtr<ISequencer> ActiveSequencer = EdMode->GetFirstActiveSequencer();
	if (!ActiveSequencer)
	{
		return;
	}
	
	FIntPoint Origin, Size;
	Client->GetViewportDimensions(Origin, Size);
	if (Size.X == 0.0f)
	{
		return;
	}
	
	const float ViewPortSize = static_cast<float>(Size.X);
	
	AccumulatedChange += InMouseDeltaX;
	
	const float FloatViewDiff = AccumulatedChange / ViewPortSize;

	const FFrameRate TickResolution = ActiveSequencer->GetFocusedTickResolution();
	const FAnimatedRange Range = ActiveSequencer->GetViewRange();
	const TRange<FFrameNumber> ViewRange(TickResolution.AsFrameNumber(Range.GetLowerBoundValue()), TickResolution.AsFrameNumber(Range.GetUpperBoundValue()));
	FFrameNumber FrameDiff = ViewRange.Size<FFrameNumber>() * FloatViewDiff;
	
	FFrameTime SnappedTime = StartingFrame + FrameDiff;
	ActiveSequencer->SnapSequencerTime(SnappedTime);
	ActiveSequencer->SetLocalTime(SnappedTime);
}

void UMoveSequencerTimeSliderViewportInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	Super::OnDragEnd(InDragEndPos);
	
	if (!EdMode)
	{
		return;
	}

	if (const TSharedPtr<ISequencer> ActiveSequencer = EdMode->GetFirstActiveSequencer())
	{
		if (NextPlayerStatus == EMovieScenePlayerStatus::Stopped)
		{
			//Call Pause() instead of SetPlaybackStatus(EMovieScenePlayerStatus::Stopped)
			//so the correct delegates/evals can happen so all systems like audio are probably stopped (Pause set's Stopped status).
			ActiveSequencer->Pause();
		}
		else
		{
			ActiveSequencer->SetPlaybackStatus(NextPlayerStatus);
		}
		ActiveSequencer->OnEndScrubbingEvent().Broadcast();
	}
}
