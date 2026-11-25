// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "MuCOE/Nodes/CustomizableObjectNodeParameter.h"

#include "CONodeGameplayTagsParameter.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API


UCLASS(MinimalAPI)
class UCONodeGameplayTagsParameter : public UCustomizableObjectNodeParameter
{
public:
	GENERATED_BODY()

	/** Default value of the parameter. */
	UPROPERTY(EditAnywhere, Category = CustomizableObject)
	FGameplayTagContainer DefaultValue;

	// CustomizableObjectNodeParameter interface
	UE_API virtual FName GetCategory() const override;
};

#undef UE_API
