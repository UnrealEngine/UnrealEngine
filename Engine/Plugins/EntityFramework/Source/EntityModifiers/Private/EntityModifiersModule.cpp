// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityEasingModifier.h"
#include "Modules/ModuleManager.h"

class FEntityModifiersModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::EndOfEngineInit, []()
		{
			verse::easing_modifier::RegisterTypes();
		});
	}

	virtual void ShutdownModule() override
	{
		verse::easing_modifier::UnregisterTypes();
	}
};

IMPLEMENT_MODULE(FEntityModifiersModule, EntityModifiers)