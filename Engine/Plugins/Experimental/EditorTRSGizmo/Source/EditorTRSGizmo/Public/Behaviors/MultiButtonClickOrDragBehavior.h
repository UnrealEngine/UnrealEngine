// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "CoreTypes.h"
#include "Behaviors/MultiButtonClickDragBehavior.h"

#include "MultiButtonClickOrDragBehavior.generated.h"

/**
 * Similar to UMultiButtonClickDragBehavior, this also allows for both click and drag interactions.
 */
UCLASS(MinimalAPI)
class UMultiButtonClickOrDragBehavior : public USingleClickOrDragInputBehavior, public IClickBehaviorTarget, public IClickDragBehaviorTarget
{
	GENERATED_BODY()

protected:
	using USingleClickOrDragInputBehavior::Initialize;

public:
	void Initialize();

	//~ Begin IClickBehaviorTarget
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override;
	//~ End IClickBehaviorTarget

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	virtual void OnClickDrag(const FInputDeviceRay& DragPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& ReleasePos) override;
	virtual void OnTerminateDragSequence() override;
	//~ End IClickDragBehaviorTarget

	//~ Begin UInputBehavior
	virtual FInputCaptureRequest WantsCapture(const FInputDeviceState& InputState) override;
	virtual FInputCaptureUpdate BeginCapture(const FInputDeviceState& InputState, EInputCaptureSide eSide) override;
	virtual FInputCaptureUpdate UpdateCapture(const FInputDeviceState& InputState, const FInputCaptureData& CaptureData) override;
	//~ End UInputBehavior

	/** Enable the specified button for capture. */
	void EnableButton(const FKey& InButton);

	/** Disable the specified button to prevent capture. */
	void DisableButton(const FKey& InButton);

public:
	/** Lambda implementation of IsHitByClick */
	TUniqueFunction<FInputRayHit(const FInputDeviceRay& ClickPos)> IsHitByClickFunc = [](const FInputDeviceRay&) { return FInputRayHit(); };

	/** Lambda implementation of OnClicked */
	TUniqueFunction<void(const FInputDeviceRay& ClickPos)> OnClickedFunc = [](const FInputDeviceRay&) {};

	/** Lambda implementation of CanBeginClickDragSequence */
	TUniqueFunction<FInputRayHit(const FInputDeviceRay& PressPos)> CanBeginClickDragFunc = [](const FInputDeviceRay&) { return FInputRayHit(); };

	/** Lambda implementation of OnClickPress */
	TUniqueFunction<void(const FInputDeviceRay& PressPos)> OnClickPressFunc = [](const FInputDeviceRay&) {};

	/** Lambda implementation of OnClickDrag */
	TUniqueFunction<void(const FInputDeviceRay& PressPos)> OnClickDragFunc = [](const FInputDeviceRay&) {};

	/** Lambda implementation of OnClickRelease */
	TUniqueFunction<void(const FInputDeviceRay& ReleasePos)> OnClickReleaseFunc = [](const FInputDeviceRay&) {};

	/** Lambda implementation of OnTerminateDragSequence */
	TUniqueFunction<void()> OnTerminateFunc = []() {};

	/** Lambda implementation of OnStateUpdated */
	TUniqueFunction<void(const FInputDeviceState& Input)> OnStateUpdated = [](const FInputDeviceState&) {};

	/** If true (default), then if the click-mouse-down does not hit a valid click target (determined by IClickBehaviorTarget::IsHitByClick),
	 * then the Drag will be initiated, contingent on mouse travel distance (ClickDistanceThreshold). */
	UPROPERTY()
	bool bTryBeginDragIfClickTargetNotHit = true;

private:
	/** @return true if any captured button is down. */
	bool IsAnyButtonDown(const FInputDeviceState& InInput);

	/** @return true if any captured button changed its bPressed/bReleased state. */
	bool DidAnyButtonChangeState(const FInputDeviceState& InInput) const;

	/** @return true if left mouse button is handled. */
	bool HandlesLeftMouseButton() const;

	/** @return true if middle mouse button is handled. */
	bool HandlesMiddleMouseButton() const;

	/** @return true if right mouse button is handled. */
	bool HandlesRightMouseButton() const;

	/** mouse buttons that need to be captured. Left=0, Middle=1, Right=2*/
	uint8 CapturedInputs[3] = {0 ,0, 0};
};
