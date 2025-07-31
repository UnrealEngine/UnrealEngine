// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/MouseWheelBehavior.h"
#include "ViewportInteraction.h"

#include "ViewportZoomInteraction.generated.h"

/**
 * Implements a viewport interaction to change the current zoom level, using either keyboard inputs or the mouse wheel
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportZoomInteraction
	: public UViewportInteraction
	, public IMouseWheelBehaviorTarget
	, public IKeyInputBehaviorTarget
{
	GENERATED_BODY()

public:
	UViewportZoomInteraction();

	//~ Begin IMouseWheelBehaviorTarget
	virtual FInputRayHit ShouldRespondToMouseWheel(const FInputDeviceRay& InCurrentPos) override;
	virtual void OnMouseWheelScrollUp(const FInputDeviceRay& InCurrentPos) override;
	virtual void OnMouseWheelScrollDown(const FInputDeviceRay& InCurrentPos) override;
	//~ End IMouseWheelBehaviorTarget

	//~ Begin IKeyInputBehaviorTarget
	virtual void OnKeyPressed(const FKey& InKeyID) override;
	virtual void OnKeyReleased(const FKey& InKeyID) override;
	virtual void OnForceEndCapture() override;
	//~ End IKeyInputBehaviorTarget

	//~ Begin UViewportInteractionBase
	virtual void Tick(float InDeltaTime) const override;
	//~ End UViewportInteractionBase

private:
	void OrthographicZoom(bool bInZoomIn, float InZoomMultiplier = 1.0f, bool bInForceZoomToCenter = false) const;
	void PerspectiveZoom(bool bInZoomIn) const;
	void MouseWheelZoom(bool bInZoomIn) const;

	void OnClickPress(const FInputDeviceRay& InPressPos);
	void OnClickRelease(const FInputDeviceRay& InReleasePos);
	void OnClickDrag(const FInputDeviceRay& InDragPos);

	int16 ZoomDirection = 0;

	// TODO: make them customizable
	FKey ZoomIn = EKeys::Add;
	FKey ZoomOut = EKeys::Subtract;

	float LastZoomDragY;
};
