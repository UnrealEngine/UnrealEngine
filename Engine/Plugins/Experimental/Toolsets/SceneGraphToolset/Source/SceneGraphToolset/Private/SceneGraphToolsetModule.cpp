// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "SceneGraphToolset.h"

class FSceneGraphToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(USceneGraphToolset::StaticClass());
		// Editor-only by design: prefabs and property overrides are WITH_EDITOR concepts, so there is no
		// EnableCookedRuntimeSupport call here.
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(USceneGraphToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FSceneGraphToolsetModule, SceneGraphToolset)
