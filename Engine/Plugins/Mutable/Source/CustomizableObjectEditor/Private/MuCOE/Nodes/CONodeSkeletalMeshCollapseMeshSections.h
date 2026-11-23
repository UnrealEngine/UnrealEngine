// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraphPin.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeSkeletalMeshCollapseMeshSections.generated.h"

namespace ENodeTitleType { enum Type : int; }

class UCustomizableObjectNodeRemapPins;


/** Merges the sections of the input Skeletal Mesh that use the same material, reducing the number of draw calls. */
UCLASS()
class UCONodeSkeletalMeshCollapseMeshSections : public UCustomizableObjectNode
{
	GENERATED_BODY()

public:
	// EdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;

protected:
	// UCustomizableObjectNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;

public:
	/** Skeletal Mesh whose sections are merged. */
	UPROPERTY()
	FEdGraphPinReference SkeletalMeshPin;

private:
	UPROPERTY()
	FEdGraphPinReference OutputPin;
};
