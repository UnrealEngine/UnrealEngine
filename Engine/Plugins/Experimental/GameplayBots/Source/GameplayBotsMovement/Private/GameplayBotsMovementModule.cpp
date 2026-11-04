// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotGameAdapter.h"
#include "BotMovementFeature.h"
#include "Modules/ModuleManager.h"

class FGameplayBotsMovementModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UBotGameAdapter::RegisterDefaultFeatureClass(UBotMovementFeature::StaticClass());
	}
};

IMPLEMENT_MODULE(FGameplayBotsMovementModule, GameplayBotsMovement)
