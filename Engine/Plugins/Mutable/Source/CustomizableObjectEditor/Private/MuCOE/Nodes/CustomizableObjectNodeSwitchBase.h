// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CustomizableObjectNodeSwitchBase.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

namespace ENodeTitleType { enum Type : int; }

class FArchive;
class UCustomizableObjectNodeRemapPins;
class UObject;
struct FFrame;


UCLASS(MinimalAPI, Abstract)
class UCustomizableObjectNodeSwitchBase : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()
	
	// Begin EdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;
	virtual void PinConnectionListChanged(UEdGraphPin* Pin) override;
	virtual void PostPasteNode() override;

	// UCustomizableObjectNode interface
	virtual void BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion) override;
	virtual void PostBackwardsCompatibleFixup() override;
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;

	/** Get the output pin category. Override. */
	virtual FName GetCategory() const PURE_VIRTUAL(UCustomizableObjectNodeSwitchBase::GetCategory, return {}; );
	
	/** Links the PostEditChangeProperty delegate */
	void LinkPostEditChangePropertyDelegate(const UEdGraphPin& Pin);

	/** Get the ouput pin name. Override. */
	virtual FString GetOutputPinName() const;

private:
	/** Last NodeEnumParameter connected. Used to remove the callback once disconnected. */
	TWeakObjectPtr<UCustomizableObjectNode> LastNodeEnumParameterConnected;

	/** NodeEnumParameter property changed callback function. Reconstructs the node. */
	UFUNCTION()
	void EnumParameterPostEditChangeProperty(FPostEditChangePropertyDelegateParameters& Parameters);

public:
	UPROPERTY()
	FEdGraphPinReference SwitchParameterPinReference;
	
	UPROPERTY()
	TArray<FEdGraphPinReference> SwitchPins;
};

#undef UE_API
