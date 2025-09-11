// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MultiButtonClickDragBehavior.h"
#include "ViewportClickDragBehavior.generated.h"

/**
 * 
 */
UCLASS(MinimalAPI)
class UViewportClickDragBehavior : public UMultiButtonClickDragBehavior
{
	GENERATED_BODY()

public:

	enum class ETriggerMode
	{
		/** Mouse buttons must have been clicked to start a drag */
		Press,
		/** Mouse buttons need only to be held down to start a drag */
		Down
	};

	enum class EModifierMode
	{
		/** Modifiers are checked on the initial press */
		OnInitialPress,
		/** Modifiers are always checked */
		Continuous
	};

	/**
	 * Set the priority this Drag Behavior will return from GetPriority once the current interaction is confirmed to be a drag.
	 * Should be higher than its DefaultPriority, and higher than the priority of any other behavior it wants to steal capture from
	 */
	EDITORINTERACTIVETOOLSFRAMEWORK_API void SetDragConfirmedPriority(FInputCapturePriority InDragConfirmedPriority);

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputCapturePriority GetPriority() override;

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputCaptureRequest WantsCapture(const FInputDeviceState& InputState) override;
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual void ForceEndCapture(const FInputCaptureData& CaptureData) override;

	void SetRequireAllButtons(bool bInRequireAllButtons) { bRequireAllButtons = bInRequireAllButtons; }
	void SetTriggerMode(ETriggerMode InTriggerMode) { TriggerMode = InTriggerMode; }
	void SetModifierMode(EModifierMode InModifierMode) { ModifierMode = InModifierMode; }

protected:

	/** @return true if all target buttons are down. */
	bool HasButtonsDown(const FInputDeviceState& InInput);
	
	/** @return true if any target button has been pressed. */
    bool AreAnyButtonsPressed(const FInputDeviceState& InInput);

	/** Distance after which a drag is considered such */
	float ClickDistanceThreshold = 1.0f;
	
	bool bRequireAllButtons = false;
	ETriggerMode TriggerMode = ETriggerMode::Press;
	EModifierMode ModifierMode = EModifierMode::OnInitialPress;

	/** Cached cursor position */
	FVector2D MouseDownPosition;

	TOptional<float> MouseTraveledDistance;

	/**
	 * This is essentially a hack. When this behavior knows it doesn't want an input event, it falls back to this priority.
	 * This works around behavioral awkwardness with how capture stealing is currently implemented.
	 */
	FInputCapturePriority NoCapturePriority = FInputCapturePriority(INT32_MAX);

	/**
	 * The priority this Drag Behavior will return from GetPriority once the current interaction is confirmed to be a drag.
	 * Should be higher than its DefaultPriority, and higher than the priority of any other behavior it wants to steal capture from
	 */
	FInputCapturePriority DragConfirmedPriority;
};
