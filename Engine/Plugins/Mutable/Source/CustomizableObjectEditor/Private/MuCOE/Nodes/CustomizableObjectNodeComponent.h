// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CustomizableObjectNodeComponent.generated.h"

class UEdGraphPin;


UCLASS(abstract)
class CUSTOMIZABLEOBJECTEDITOR_API UCustomizableObjectNodeComponent : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()

	// UEdGraphNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual FLinearColor GetNodeTitleColor() const override;

	// UCustomizableObjectNode interface
	virtual bool IsAffectedByLOD() const override;

public:

	UPROPERTY(EditAnywhere, Category = PassthroughMesh)
	FName ComponentName = "Default name";

	UPROPERTY()
	FEdGraphPinReference OutputPin;

	UPROPERTY()
	FEdGraphPinReference ComponentNamePin;

};

