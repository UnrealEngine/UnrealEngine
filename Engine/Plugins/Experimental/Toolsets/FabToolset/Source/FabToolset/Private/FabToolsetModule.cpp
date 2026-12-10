// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "FabToolset.h"

class FFabToolsetModule : public IModuleInterface
{
public:
	// virtual and override on both: without them a signature that drifts from IModuleInterface
	// compiles as a new private method, the toolset silently stops registering, and the only
	// symptom is every tool in this module missing from the agent's list.
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UFabToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UFabToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FFabToolsetModule, FabToolset)
