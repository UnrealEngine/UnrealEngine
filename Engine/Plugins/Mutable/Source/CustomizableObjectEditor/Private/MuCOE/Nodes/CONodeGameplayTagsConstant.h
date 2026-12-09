// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayTagContainer.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CONodeGameplayTagsConstant.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

namespace ENodeTitleType { enum Type : int; }

class UCustomizableObjectNodeRemapPins;


UCLASS()
class UCONodeGameplayTagsConstant : public UCustomizableObjectNode
{
	GENERATED_BODY()

public:
	/** Value of the Node. */
	UPROPERTY(EditAnywhere, Category = CustomizableObject)
	FGameplayTagContainer Value;

	// UEdGraphNode interface
	UE_API virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual FText GetTooltipText() const override;

	// UCustomizableObjectNode interface
	UE_API virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
};


#undef UE_API
