// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorDragTools/DragToolInteraction.h"
#include "SKMModelingToolsGeometryPolyLassoMarqueeSelection.generated.h"

class UGeometrySelectionManager;

UCLASS(MinimalAPI, Transient)
class USkeletalMeshModelingToolsGeometryPolyLassoMarqueeSelection : public UDragToolInteraction
{
	GENERATED_BODY()

public:
	USkeletalMeshModelingToolsGeometryPolyLassoMarqueeSelection();

	void BindSelectionManager(UGeometrySelectionManager* InSelectionManager);

	virtual void Draw(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI) override;

	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnDragStart(const FInputDeviceRay& InPressPos) override;
	virtual void OnDrag(const FDragArgs& InDrag) override;
	virtual void OnDragEnd(const FInputDeviceRay& InReleasePos) override;

protected:
	TWeakObjectPtr<UGeometrySelectionManager> SelectionManager;

	TWeakObjectPtr<UViewportClickDragBehavior> ClickDragInputBehavior;

	TArray<FInputDeviceRay> DeviceRays;
};
