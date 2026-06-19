// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityConfigTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMassGameplayToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UMassEntityConfigTools::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(UMassEntityConfigTools::StaticClass());
		}
	}
};

IMPLEMENT_MODULE(FMassGameplayToolsetModule, MassGameplayToolset);
