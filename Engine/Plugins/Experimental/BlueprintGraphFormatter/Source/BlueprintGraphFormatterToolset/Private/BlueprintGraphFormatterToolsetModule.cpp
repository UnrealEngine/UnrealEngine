// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraphFormatterToolset.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FBlueprintGraphFormatterToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UBlueprintGraphFormatterToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UBlueprintGraphFormatterToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FBlueprintGraphFormatterToolsetModule, BlueprintGraphFormatterToolset)
