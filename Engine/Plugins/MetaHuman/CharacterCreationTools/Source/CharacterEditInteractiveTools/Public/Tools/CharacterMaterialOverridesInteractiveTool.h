// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "Tools/CharacterEditInteractiveTool.h"
#include "Tools/MaterialEditing/CharacterMaterialOverrideState.h"

#include "CharacterMaterialOverridesInteractiveTool.generated.h"

class UCharacterPreviewMaterialTool;

UCLASS(MinimalAPI)
class UCharacterMaterialOverridesInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	/** Registry key of the existing preview-material tool. */
	UPROPERTY()
	FName ToolName;

	//~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface
};

UCLASS(MinimalAPI)
class UCharacterMaterialOverridesInteractiveToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** Includes empty catalog rows for display; only assigned overrides are committed. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides")
	FCharacterMaterialOverrideState State;

	/** Slots the preview-material config allows overriding, with their labels. */
	UPROPERTY(Transient, NonTransactional)
	TArray<FCharacterMaterialOverrideSlotInfo> AvailableSlots;

	UPROPERTY(Transient, NonTransactional)
	bool bLastEditWasInteractive = false;

	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
};

/** Edits the preview-material tool's overrides without a separate Accept/Cancel workflow. */
UCLASS(MinimalAPI)
class UCharacterMaterialOverridesInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	//~End UInteractiveTool interface

private:
	void RefreshProperties();
	void SynchronizeHostState();

	UPROPERTY()
	TObjectPtr<UCharacterPreviewMaterialTool> HostTool;

	UPROPERTY()
	TObjectPtr<UCharacterMaterialOverridesInteractiveToolProperties> ToolProperties;

	FDelegateHandle HostOnChangedHandle;

	UPROPERTY(Transient, NonTransactional)
	bool bApplyingPanelEdit = false;
};
