// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "ConsoleToolset.h"

#define LOCTEXT_NAMESPACE "FConsoleToolsetModule"

class FConsoleToolsetModule : public IModuleInterface
{
	void StartupModule()
	{
		UToolsetRegistry::RegisterToolsetClass(UConsoleToolset::StaticClass());
		UToolsetRegistry::EnableCookedRuntimeSupport(TEXT("ConsoleToolset"));
	}

	void ShutdownModule()
	{
		UToolsetRegistry::UnregisterToolsetClass(UConsoleToolset::StaticClass());
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FConsoleToolsetModule, ConsoleToolset)
