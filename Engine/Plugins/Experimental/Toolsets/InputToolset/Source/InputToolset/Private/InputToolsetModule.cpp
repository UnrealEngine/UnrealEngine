// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "InputToolset.h"

class FInputToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UInputToolset::StaticClass());
		UToolsetRegistry::EnableCookedRuntimeSupport(TEXT("InputToolset"));
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(UInputToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FInputToolsetModule, InputToolset)
