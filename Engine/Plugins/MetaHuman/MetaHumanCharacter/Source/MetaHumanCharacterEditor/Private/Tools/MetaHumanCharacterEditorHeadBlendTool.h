// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "SingleSelectionTool.h"
#include "MetaHumanCharacter.h"

#include "MetaHumanCharacterEditorHeadBlendTool.generated.h"

UCLASS()
class UMetaHumanCharacterEditorHeadBlendToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

UCLASS()
class UMetaHumanCharacterEditorHeadBlendToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

};

UCLASS()
class UMetaHumanCharacterEditorHeadBlendTool : public USingleSelectionTool
{
	GENERATED_BODY()

public:
	/** Get the Blend Tool properties. */
	UMetaHumanCharacterEditorHeadBlendToolProperties* GetBlendToolProperties() const { return BlendProperties; }

	//~Begin USingleTargetWithSelectionTool interface
	virtual void Setup();
	virtual void Shutdown(EToolShutdownType InShutdownType);

	virtual bool HasCancel() const { return true; }
	virtual bool HasAccept() const { return true; }
	virtual bool CanAccept() const { return true; }

	virtual void OnPropertyModified(UObject* InPropertySet, FProperty* InProperty) override;
	//~End USingleTargetWithSelectionTool interface

private:

	void UpdateBlendSettings();

private:

	friend class FHeadBlendToolCommandChange;

	/** Properties of the Eyes Tool. These are displayed in the details panel when the tool is activated. */
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorHeadBlendToolProperties> BlendProperties;
};