// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "CONodeSkeletalMeshModify.generated.h"

/** Method used to identify a MaterialSlot to Modify. */
UENUM()
enum class EMaterialSlotSearchType
{
	/** Use Name to identify the MaterialSlot. */
	Name,

	/** Use Index to identify the MaterialSlot. */
	Index
};

/** Base class for all skeletal mesh slot pins. */
UCLASS()
class UCONodeMutableSkeletalMeshModifySlotPinData : public UCustomizableObjectNodePinData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = Slot, meta=(DisplayName="Search By"))
	EMaterialSlotSearchType SearchMaterialSlotBy = EMaterialSlotSearchType::Name;

	/** Material slot name to override. */
	UPROPERTY(EditAnywhere, Category = Slot, meta=(EditCondition = "SearchMaterialSlotBy==EMaterialSlotSearchType::Name", EditConditionHides))
	FName SlotName;

	/** Material slot index to override. */
	UPROPERTY(EditAnywhere, Category = Slot, meta=(EditCondition="SearchMaterialSlotBy==EMaterialSlotSearchType::Index", EditConditionHides, ClampMin = "0", ClampMax = "127"))
	int32 SlotIndex = 0;
};


UCLASS()
class UCONodeSkeletalMeshModify : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()

	// UEdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;
	
	// UCustomizableObjectNode interface
	virtual TSharedPtr<IDetailsView> CustomizePinDetails(const UEdGraphPin& Pin) const override;
	virtual bool HasPinViewer() const override;
	virtual EAddPinNodeButtonLocation GetAddPinButtonNodeSide() const override;
	virtual FText GetAddPinButtonText() const override;
	virtual FText GetAddPinButtonTooltipText() const override;
	virtual void AddPinFromUI() override;
	virtual bool CanPinBeRemoved(const UEdGraphPin& Pin) const override;
	virtual bool CanPinBeHidden(const UEdGraphPin& Pin) const override;

protected:
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual UCustomizableObjectNodeRemapPins* CreateRemapPinsDefault() const override;

public:
	// Own Interface : Editable area of the pin name management
	virtual bool CanRenamePin(const UEdGraphPin& Pin) const override;
	virtual EEditablePinNameBoxVisibilityPolicy GetEditablePinNameVisibilityPolicy(const UEdGraphPin& Pin) const override;
	virtual void SetPinEditableName(const UEdGraphPin& Pin, const FText& Value) override;
	virtual FText GetPinEditableName(const UEdGraphPin& Pin) const override;
	
	bool IsSlotPin(const UEdGraphPin& Pin) const;
	FName GetTargetSlotName(const UEdGraphPin& Pin) const;

	/** Returns true if the given slot pin targets its material slot by index instead of by name. */
	bool IsTargetByIndex(const UEdGraphPin& Pin) const;

	/** Returns the target slot index for the given slot pin (only meaningful when IsTargetByIndex is true). */
	int32 GetTargetSlotIndex(const UEdGraphPin& Pin) const;

	UPROPERTY()
	FEdGraphPinReference MutableSkeletalMeshPin;
};
