// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportInteractions/ViewportClickInteraction.h"
#include "SKMModelingToolsGeometryClickSelection.generated.h"

class UGeometrySelectionManager;

UCLASS(MinimalAPI, Transient)
class USkeletalMeshModelingToolsGeometryClickSelection
	: public UViewportInteraction
	, public IClickBehaviorTarget
{
	GENERATED_BODY()

public:
	USkeletalMeshModelingToolsGeometryClickSelection();
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override;

	void BindSelectionManager(UGeometrySelectionManager* InSelectionManager);

	virtual TArray<FEditorModeID> GetUnsupportedModes() const override {return {};}
	
protected:
	
	TWeakObjectPtr<UGeometrySelectionManager> SelectionManager;
};

