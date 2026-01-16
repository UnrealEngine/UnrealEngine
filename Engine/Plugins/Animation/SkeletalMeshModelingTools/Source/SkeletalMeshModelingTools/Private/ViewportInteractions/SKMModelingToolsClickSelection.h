// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportInteractions/ViewportClickInteraction.h"
#include "SKMModelingToolsClickSelection.generated.h"


UCLASS(MinimalAPI, Transient)
class USkeletalMeshModelingToolsClickSelection
	: public UViewportClickInteraction
{
	GENERATED_BODY()

public:
	USkeletalMeshModelingToolsClickSelection();
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;

protected:
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;
};

