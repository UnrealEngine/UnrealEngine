// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ViewportInteractions/ViewportDragInteraction.h"
#include "MovieSceneFwd.h"
#include "MoveSequencerTimeSliderViewportInteraction.generated.h"

class FSequencerEdMode;
/**
 * 
 */
UCLASS()
class SEQUENCER_API UMoveSequencerTimeSliderViewportInteraction : public UViewportDragInteraction
{
	GENERATED_BODY()
	
public:
	UMoveSequencerTimeSliderViewportInteraction();
	
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override;
	virtual bool CanBeActivated(const FInputDeviceState& InInputDeviceState = FInputDeviceState()) const override;
	virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) override;
	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	virtual void OnDragEnd(const FInputDeviceRay& InDragEndPos) override;
	
	FSequencerEdMode* EdMode = nullptr;
	
private:
	float AccumulatedChange = 0.0f;
	FFrameTime StartingFrame;
	EMovieScenePlayerStatus::Type NextPlayerStatus = EMovieScenePlayerStatus::Stopped;
};
