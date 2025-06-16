// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "StateTreeStyle.h"

class FStateTreeDeveloperModule final : public IModuleInterface
{
	//~ Begin IModuleInterface
	virtual void StartupModule() override
	{
		FStateTreeStyle::Register();
	}

	virtual void ShutdownModule() override
	{
		FStateTreeStyle::Unregister();
	}
	//~ End IModuleInterface
};

IMPLEMENT_MODULE(FStateTreeDeveloperModule, StateTreeDeveloper)
