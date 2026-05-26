// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Validation/DisplayClusterConfigurationValidator.h"

#include "DisplayClusterConfigurationValidator_Subobjects.generated.h"


/**
 * nDisplay configuration validator
 * 
 * Validates the mandatory configuration subobjects.
 */
UCLASS()
class DISPLAYCLUSTERCONFIGURATOR_API UDisplayClusterConfigurationValidator_Subobjects
	: public UDisplayClusterConfigurationValidator
{
	GENERATED_BODY()

public:

	//~ Begin UDisplayClusterConfigurationValidator
	virtual EValidationPhase GetValidationPhase() const override;
	virtual FText GetValidatorName() const override;
	virtual void Validate(const UDisplayClusterBlueprint* DCBlueprint, const UDisplayClusterConfigurationData* ConfigData) override;
	//~ End UDisplayClusterConfigurationValidator
};
