// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InteractiveToolBuilder.h"
#include "StructUtils/StructView.h"
#include "Tools/CharacterEditInteractiveTool.h"
#include "Tools/MaterialEditing/CharacterMaterialOverrideState.h"

#include "CharacterMaterialOverridesInteractiveTool.generated.h"

class UCharacterMaterialEditTool;

UCLASS(MinimalAPI)
class UCharacterMaterialOverridesInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	/** Registry key of the existing material-edit tool. */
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

	/** Slots the material-edit config set allows overriding, with their labels. */
	UPROPERTY(Transient, NonTransactional)
	TArray<FCharacterMaterialOverrideSlotInfo> AvailableSlots;

	UPROPERTY(Transient, NonTransactional)
	bool bLastEditWasInteractive = false;

	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
};

/** Edits the material-edit tool's overrides without a separate Accept/Cancel workflow. */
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
	void SynchronizeHostState(FConstStructView Payload);

	UPROPERTY()
	TObjectPtr<UCharacterMaterialEditTool> HostTool;

	UPROPERTY()
	TObjectPtr<UCharacterMaterialOverridesInteractiveToolProperties> ToolProperties;

	FDelegateHandle HostOnChangedHandle;

	UPROPERTY(Transient, NonTransactional)
	bool bApplyingPanelEdit = false;
};
