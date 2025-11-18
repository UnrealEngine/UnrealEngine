// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateCentricView/StateCentricViewPerUserSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateCentricViewPerUserSettings)

UStateCentricViewPerUserSettings::UStateCentricViewPerUserSettings()
{
	FStateCentricViewPerUserSetting DefaultPerUserSettings;
	DefaultPerUserSettings.ParentHireachyLOD = EExtendableNodeLOD::Minimal;
	DefaultPerUserSettings.InTransitionViewLOD = EExtendableNodeLOD::Minimal;
	DefaultPerUserSettings.OutTransitionLOD = EExtendableNodeLOD::Full;
	// @TODO: Feedback here was 2 in passing, but that seems super low.
	DefaultPerUserSettings.NumParentsShown = 4; 
	PerSchemaSettings.Emplace(UStateTreeSchema::StaticClass(), DefaultPerUserSettings);
}

#if WITH_EDITOR

FText UStateCentricViewPerUserSettings::GetSectionText() const
{
	return NSLOCTEXT("StateTreeEditor", "StateCentricViewPerUserSettingsName", "State Centric View Per User");
}

FText UStateCentricViewPerUserSettings::GetSectionDescription() const
{
	return NSLOCTEXT("StateTreeEditor", "StateCentricViewPerUserSettingsDescription", "Experimental. Configure per user options for state centric view.");
}

#endif // WITH_EDITOR

FName UStateCentricViewPerUserSettings::GetCategoryName() const
{
	// @TODO: Change me
	return FName(TEXT("Plugins"));
}
