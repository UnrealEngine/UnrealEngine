// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "SceneQueryToolset.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FPlayCheckSceneToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(USceneQueryToolset::StaticClass());
		// On a dedicated server PlayCheckToolset does not load, so this module opts the plugin in itself.
		UToolsetRegistry::EnableCookedRuntimeSupport(TEXT("PlayCheck"));
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(USceneQueryToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FPlayCheckSceneToolsetModule, PlayCheckSceneToolset)
