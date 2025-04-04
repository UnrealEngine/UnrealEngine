// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseTools/SingleTargetWithSelectionTool.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

#include "MetaHumanCharacterEditorCostumeTools.generated.h"

class UMetaHumanCharacter;
class UMetaHumanCollection;
class UMetaHumanWardrobeItem;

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

USTRUCT()
struct FMetaHumanCharacterEditorCostumeItem
{
	GENERATED_BODY()

	UPROPERTY()
	FName SlotName;

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanWardrobeItem> WardrobeItem;

	UPROPERTY(EditAnywhere, Category = "Overrides", meta = (HideAlphaChannel))
	FLinearColor PrimaryColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, Category = "Overrides", meta = (HideAlphaChannel))
	FLinearColor SecondaryColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, Category = "Overrides", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float HorizontalShift = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Overrides", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float VerticalShift = 0.5f;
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
	TObjectPtr<UMetaHumanCollection> Collection;

	/** The array of costume items containing costume parameters */
	UPROPERTY(EditAnywhere, Category = "Costume", meta = (ShowOnlyInnerProperties))
	TArray<FMetaHumanCharacterEditorCostumeItem> CostumeItems;
};

/**
 * The Costume Tool allows the user to add, remove and apply adornments, such as hair and clothing
 */
UCLASS()
class UMetaHumanCharacterEditorCostumeTool : public USingleTargetWithSelectionTool
{
	GENERATED_BODY()

public:
	/** Get the Costume Tool properties. */
	UMetaHumanCharacterEditorCostumeToolProperties* GetCostumeToolProperties() const { return PropertyObject; }

	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	//~End UInteractiveTool interface

private:

	void UpdateCostumeItems();

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorCostumeToolProperties> PropertyObject;
};
