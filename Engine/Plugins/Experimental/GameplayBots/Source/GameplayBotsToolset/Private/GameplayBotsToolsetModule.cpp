// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameplayBotsToolset.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FGameplayBotsToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UGameplayBotsToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UGameplayBotsToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FGameplayBotsToolsetModule, GameplayBotsToolset)
