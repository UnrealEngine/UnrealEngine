// Copyright Epic Games, Inc. All Rights Reserved.

#include "KnowledgeBaseTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FKnowledgeBaseToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UKnowledgeBaseTools::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(UKnowledgeBaseTools::StaticClass());
		}
	}
};

IMPLEMENT_MODULE(FKnowledgeBaseToolsetModule, KnowledgeBaseToolset);
