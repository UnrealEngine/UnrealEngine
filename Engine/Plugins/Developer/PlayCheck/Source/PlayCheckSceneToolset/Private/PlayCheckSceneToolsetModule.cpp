// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
