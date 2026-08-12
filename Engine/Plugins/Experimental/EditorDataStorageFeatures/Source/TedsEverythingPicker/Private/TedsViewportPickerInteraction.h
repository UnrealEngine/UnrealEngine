// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ViewportInteractions/ViewportClickInteraction.h"
#include "TedsViewportPickerInteraction.generated.h"

class FEdModeTedsViewportPicker;

/**
 * Viewport interaction that drives FEdModeTedsViewportPicker's hover/click.
 * Mirrors UActorPickerViewportInteraction but points at the TEDS viewport picker mode.
 */
UCLASS()
class UTedsViewportPickerInteraction : public UViewportClickInteraction, public IHoverBehaviorTarget
{
	GENERATED_BODY()

public:
	UTedsViewportPickerInteraction();

	virtual void OnClickDown(const FInputDeviceRay& InClickPos) override;

	virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos) override;
	virtual void OnBeginHover(const FInputDeviceRay& DevicePos) override;
	virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override;
	virtual void OnEndHover() override;

	void SetMode(const TSharedPtr<FEdModeTedsViewportPicker>& InMode);

protected:
	virtual void BuildBehaviors() override;
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;

	TWeakPtr<FEdModeTedsViewportPicker> WeakMode;
};
