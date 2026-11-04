// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDepthGeneratorTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMetaHumanDepthGeneratorToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		ToolsetClass = UMetaHumanDepthGeneratorTools::StaticClass();
		UToolsetRegistry::RegisterToolsetClass(ToolsetClass);
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
		}
	}

private:

	UClass* ToolsetClass = nullptr;
};

IMPLEMENT_MODULE(FMetaHumanDepthGeneratorToolsetModule, MetaHumanDepthGeneratorToolset);
