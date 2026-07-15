// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "ToolsetRegistry/WorldContextResolver.h"

namespace UE::ToolsetRegistry::Private
{
	UObject* ResolveWorldContextFromEngine()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			if (WorldContext.WorldType == EWorldType::Game ||
				WorldContext.WorldType == EWorldType::PIE)
			{
				return WorldContext.World();
			}
		}
		return nullptr;
	}
}

class FToolsetRegistryEngineModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::ToolsetRegistry::SetWorldContextResolver(
			&UE::ToolsetRegistry::Private::ResolveWorldContextFromEngine);
	}

	virtual void ShutdownModule() override
	{
		UE::ToolsetRegistry::SetWorldContextResolver({});
	}
};

IMPLEMENT_MODULE(FToolsetRegistryEngineModule, ToolsetRegistryEngine);
