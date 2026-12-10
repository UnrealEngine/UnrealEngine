// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameTime.h"
#include "UObject/Object.h"
#include "ViewportInteractions/ViewportDragInteraction.h"
#include "MovieSceneFwd.h"
#include "MoveSequencerTimeSliderViewportInteraction.generated.h"

#define UE_API SEQUENCER_API

class FSequencerEdMode;
/**
 * 
 */
UCLASS(MinimalAPI)
class UMoveSequencerTimeSliderViewportInteraction : public UViewportDragInteraction
{
	GENERATED_BODY()
	
public:
	UE_API UMoveSequencerTimeSliderViewportInteraction();
	
	UE_API virtual bool CanBeActivated() const override;
	UE_API virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) override;
	UE_API virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	UE_API virtual void OnDragEnd(const FInputDeviceRay& InDragEndPos) override;
	
	FSequencerEdMode* EdMode = nullptr;
	
private:
	float AccumulatedChange = 0.0f;
	FFrameTime StartingFrame;
	EMovieScenePlayerStatus::Type NextPlayerStatus = EMovieScenePlayerStatus::Stopped;
};

#undef UE_API