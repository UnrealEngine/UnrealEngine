// Copyright Epic Games, Inc. All Rights Reserved.

#include "SourceControlPreferences.h"

#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SourceControlPreferences)

bool USourceControlPreferences::IsValidationTagEnabled()
{
	return GetDefault<USourceControlPreferences>()->bEnableValidationTag;
}

bool USourceControlPreferences::ShouldDeleteNewFilesOnRevert()
{
	return GetDefault<USourceControlPreferences>()->bShouldDeleteNewFilesOnRevert;
}

bool USourceControlPreferences::AreUncontrolledChangelistsEnabled()
{
	return GetDefault<USourceControlPreferences>()->bEnableUncontrolledChangelists;
}

bool USourceControlPreferences::RequiresRevisionControlToRenameLocalizableAssets()
{
	// This feature only works for Perforce and Lore (assume it is supported until Revision Control is configured)
	bool bRevisionControlIsSupported = true;
	ISourceControlModule& SCModule = ISourceControlModule::Get();
	if (SCModule.IsEnabled())
	{
		ISourceControlProvider& SCProvider = SCModule.GetProvider();
		bRevisionControlIsSupported = SCProvider.GetName() == "Perforce" || SCProvider.GetName() == "Lore";
	}

	return bRevisionControlIsSupported && GetDefault<USourceControlPreferences>()->bRequiresRevisionControlToRenameLocalizableAssets;
}

