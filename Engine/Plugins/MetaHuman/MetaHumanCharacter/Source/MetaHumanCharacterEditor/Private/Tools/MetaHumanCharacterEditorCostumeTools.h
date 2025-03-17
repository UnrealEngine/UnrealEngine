// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "BaseTools/SingleTargetWithSelectionTool.h"

#include "MetaHumanCharacterEditorCostumeTools.generated.h"

class UMetaHumanCharacter;
class UMetaHumanCharacterPalette;

UENUM()
enum class EMetaHumanCharacterCostumeEditingTool : uint8
{
	Costume
};

UCLASS()
class UMetaHumanCharacterEditorCostumeToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

	UPROPERTY()
	EMetaHumanCharacterCostumeEditingTool ToolType = EMetaHumanCharacterCostumeEditingTool::Costume;

protected:
	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

/**
 * The Detail Customization for this class contains the costume editing UI
 */
UCLASS(Transient)
class UMetaHumanCharacterEditorCostumeToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterPalette> Palette;
};

/**
 * The Costume Tool allows the user to add, remove and apply adornments, such as hair and clothing
 */
UCLASS()
class UMetaHumanCharacterEditorCostumeTool : public USingleTargetWithSelectionTool
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	//~End UInteractiveTool interface

protected:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> Character;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorCostumeToolProperties> PropertyObject;
};
