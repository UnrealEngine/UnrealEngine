// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNodeParameter.h"
#include "Templates/SubclassOf.h"

#include "CONodeAnimClassParameter.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

class UAnimInstance;
class UCustomizableObjectNodeRemapPins;


/** Exposes a passthrough Anim Class (a UAnimInstance subclass) as a Customizable Object parameter. */
UCLASS(MinimalAPI)
class UCONodeAnimClassParameter : public UCustomizableObjectNodeParameter
{
public:
	GENERATED_BODY()

	/** Default value of the parameter. */
	UPROPERTY(EditAnywhere, Category = CustomizableObject)
	TSubclassOf<UAnimInstance> DefaultValue;

	// CustomizableObjectNodeParameter interface
	UE_API virtual FName GetCategory() const override;
};

#undef UE_API
