// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportInteractions/ViewportClickInteraction.h"
#include "SkeletonSelectionClickInteraction.generated.h"

class FSkeletonSelectionEditMode;

UCLASS(MinimalAPI, Transient)
class USkeletonSelectionClickInteraction
	: public UViewportClickInteraction
{
	GENERATED_BODY()

public:
	USkeletonSelectionClickInteraction();
	void Bind(TSharedPtr<FSkeletonSelectionEditMode> InEditMode);
	
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;

protected:
	virtual void BuildBehaviors() override;
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;
	

	TWeakPtr<FSkeletonSelectionEditMode> EditMode;
};


UCLASS(MinimalAPI, Transient)
class USkeletonSelectionRightClickInteraction
	: public USkeletonSelectionClickInteraction
{
	GENERATED_BODY()

public:
	USkeletonSelectionRightClickInteraction();
	
protected:
	virtual void BuildBehaviors() override;
};
