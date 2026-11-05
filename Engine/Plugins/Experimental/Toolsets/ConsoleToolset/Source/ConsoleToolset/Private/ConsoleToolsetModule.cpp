// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "ConsoleToolset.h"
#include "LogsToolset.h"

#define LOCTEXT_NAMESPACE "FConsoleToolsetModule"

class FConsoleToolsetModule : public IModuleInterface
{
	void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UConsoleToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(ULogsToolset::StaticClass());
		UToolsetRegistry::EnableCookedRuntimeSupport(TEXT("ConsoleToolset"));
	}

	void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(ULogsToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UConsoleToolset::StaticClass());
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FConsoleToolsetModule, ConsoleToolset)
