// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraphPin.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeBoolAnd.generated.h"

class UCustomizableObjectNodeRemapPins;

namespace ENodeTitleType { enum Type : int; }


UCLASS()
class UCONodeBoolAnd : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()
	
protected:
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;

public:
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;

	UPROPERTY()
	FEdGraphPinReference InputBoolPinReference;
};
