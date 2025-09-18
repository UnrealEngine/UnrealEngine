// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeExternal.generated.h"


UCLASS()
class UCONodeExtensionPinData : public UCustomizableObjectNodePinData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FName Name;
};


UCLASS()
class UCONodeExternal : public UCustomizableObjectNode
{
	GENERATED_BODY()

public:
	// EdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;

	// UCustomizableObjectNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	
	UPROPERTY()
	FInstancedStruct OperationInstancedStruct;

	UPROPERTY()
	TArray<FEdGraphPinReference> InputPins;

	UPROPERTY()
	FEdGraphPinReference OutputPin;
	
	/** In case of the operation not being loaded, the node uses this cached name so we can at least show the user which operation it was. */
	UPROPERTY()
	FName CachedOperationName;
};
