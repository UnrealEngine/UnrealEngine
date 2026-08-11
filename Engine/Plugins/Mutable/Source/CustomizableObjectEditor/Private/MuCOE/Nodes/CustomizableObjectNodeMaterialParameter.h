// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNodeParameter.h"

#include "CustomizableObjectNodeMaterialParameter.generated.h"

namespace ENodeTitleType { enum Type : int; }

class UMaterialInterface;


UCLASS()
class UCustomizableObjectNodeMaterialParameter : public UCustomizableObjectNodeParameter
{
public:
	GENERATED_BODY()
	
	// CustomizableObjectNodeParameter interface
	virtual FName GetCategory() const override;
	
	/** Default value of the parameter. */
	UPROPERTY(EditAnywhere, Category=CustomizableObject)
	TSoftObjectPtr<UMaterialInterface> DefaultValue;

	UPROPERTY(EditAnywhere, Category=CustomizableObject)
	TSoftObjectPtr<UMaterialInterface> ReferenceValue;
};

