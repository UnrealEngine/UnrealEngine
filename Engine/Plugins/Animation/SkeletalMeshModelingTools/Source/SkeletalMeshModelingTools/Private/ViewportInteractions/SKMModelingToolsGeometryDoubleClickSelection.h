// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Behaviors/ViewportClickBehavior.h"
#include "ViewportInteractions/ViewportClickInteraction.h"
#include "SKMModelingToolsGeometryDoubleClickSelection.generated.h"

class UGeometrySelectionManager;
class USkeletalMeshEditingCache;

UCLASS(MinimalAPI, Transient)
class USkeletalMeshModelingToolsGeometryDoubleClickBehavior : public UViewportClickBehavior
{
	GENERATED_BODY()

protected:
	virtual TOptional<FInputCapturePriority> GetCapturePriority(
		UE::Editor::ViewportInteractions::EInputStage Stage,
		const FInputDeviceState& InputState) const override;
};

UCLASS(MinimalAPI, Transient)
class USkeletalMeshModelingToolsGeometryDoubleClickSelection
	: public UViewportClickInteraction
{
	GENERATED_BODY()

public:
	USkeletalMeshModelingToolsGeometryDoubleClickSelection();
	virtual void BuildBehaviors() override;
	virtual void OnClickUp(const FInputDeviceRay& InClickPos) override;

	void BindSelection(
		UGeometrySelectionManager* InSelectionManager,
		TFunction<USkeletalMeshEditingCache*()> InGetEditingCache);

	virtual TArray<FEditorModeID> GetUnsupportedModes() const override { return {}; }

protected:
	void SelectIsland(const FInputDeviceRay& InClickPos);
	void SelectLoop(const FInputDeviceRay& InClickPos);

	TWeakObjectPtr<UGeometrySelectionManager> SelectionManager;
	TFunction<USkeletalMeshEditingCache*()> GetEditingCache;
};
