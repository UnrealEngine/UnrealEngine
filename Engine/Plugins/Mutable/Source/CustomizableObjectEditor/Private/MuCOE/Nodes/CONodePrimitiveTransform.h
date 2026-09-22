// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraphPin.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodePrimitiveTransform.generated.h"

namespace ENodeTitleType { enum Type : int; }

class UCustomizableObjectNodeRemapPins;

/** Apply a transform to each primitive in an expression, preserving its degrees of freedom. */
UCLASS()
class UCONodePrimitiveTransform : public UCustomizableObjectNode
{
	GENERATED_BODY()

public:

	// EdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;

	// UCustomizableObjectNode interface
	virtual bool IsAffectedByLOD() const override { return false; }

protected:

	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;

public:

	UPROPERTY()
	FEdGraphPinReference InputPin;

	UPROPERTY()
	FEdGraphPinReference TransformPin;

};
