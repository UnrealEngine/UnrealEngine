// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeBoolPerPlatform.generated.h"

namespace ENodeTitleType { enum Type : int; }
class UCustomizableObjectNodeRemapPins;


UCLASS()
class UCONodeBoolPerPlatform : public UCustomizableObjectNode
{
	GENERATED_BODY()

public:
	
	// UEdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;

protected:
	
	// UCustomizableObjectNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	
public:
	
	UPROPERTY(EditAnywhere, Category = CustomizableObject)
	FPerPlatformBool Platforms;
};