// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Validation/DisplayClusterConfigurationValidator_Subobjects.h"

#include "Blueprints/DisplayClusterBlueprint.h"
#include "DisplayClusterConfigurationTypes.h"

#define LOCTEXT_NAMESPACE "DCCfgValidator_Subobjects"


UDisplayClusterConfigurationValidator::EValidationPhase UDisplayClusterConfigurationValidator_Subobjects::GetValidationPhase() const
{
	return EValidationPhase::PreDeafult;
}

FText UDisplayClusterConfigurationValidator_Subobjects::GetValidatorName() const
{
	return LOCTEXT("Validator_Name", "Subobjects");
}

void UDisplayClusterConfigurationValidator_Subobjects::Validate(const UDisplayClusterBlueprint* DCBlueprint, const UDisplayClusterConfigurationData* ConfigData)
{
	check(IsValid(DCBlueprint));
	check(IsValid(ConfigData));

	if (!IsValid(ConfigData->Cluster))
	{
		LogMissingObject(GET_MEMBER_NAME_CHECKED(UDisplayClusterConfigurationData, Cluster));
	}
}

#undef LOCTEXT_NAMESPACE
