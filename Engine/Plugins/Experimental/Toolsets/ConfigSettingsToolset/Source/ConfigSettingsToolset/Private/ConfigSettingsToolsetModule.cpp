// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "ConfigSettingsToolset.h"

#define LOCTEXT_NAMESPACE "FConfigSettingsToolsetModule"

class FConfigSettingsToolsetModule : public IModuleInterface
{
	void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UConfigSettingsToolset::StaticClass());
	}

	void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UConfigSettingsToolset::StaticClass());
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FConfigSettingsToolsetModule, ConfigSettingsToolset)
