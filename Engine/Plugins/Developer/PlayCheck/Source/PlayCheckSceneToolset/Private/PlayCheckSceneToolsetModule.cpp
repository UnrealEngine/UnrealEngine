// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "SceneQueryToolset.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FPlayCheckSceneToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(USceneQueryToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(USceneQueryToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FPlayCheckSceneToolsetModule, PlayCheckSceneToolset)
