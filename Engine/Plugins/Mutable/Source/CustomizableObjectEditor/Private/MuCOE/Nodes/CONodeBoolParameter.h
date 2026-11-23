// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNodeParameter.h"

#include "CONodeBoolParameter.generated.h"

UCLASS()
class UCONodeBoolParameter : public UCustomizableObjectNodeParameter
{
public:
	GENERATED_BODY()
	
	// CustomizableObjectNodeParameter interface
	virtual FName GetCategory() const override;
	
	/** Default value of the parameter. */
	UPROPERTY(EditAnywhere, Category=CustomizableObject)
	bool DefaultValue;
};