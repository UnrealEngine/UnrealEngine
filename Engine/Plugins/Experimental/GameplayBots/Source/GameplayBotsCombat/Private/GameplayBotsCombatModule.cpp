// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotCombatFeature.h"
#include "BotGameAdapter.h"
#include "Modules/ModuleManager.h"

class FGameplayBotsCombatModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UBotGameAdapter::RegisterDefaultFeatureClass(UBotCombatFeature::StaticClass());
	}
};

IMPLEMENT_MODULE(FGameplayBotsCombatModule, GameplayBotsCombat)
