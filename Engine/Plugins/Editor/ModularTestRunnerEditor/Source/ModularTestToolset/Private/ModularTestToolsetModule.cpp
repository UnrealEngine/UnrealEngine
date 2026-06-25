// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestToolsetModule.h"

#include "ModularTestToolset.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

void FModularTestToolsetModule::StartupModule()
{
#if WITH_MODULAR_TEST_RUNNER
	UToolsetRegistry::RegisterToolsetClass(UModularTestToolset::StaticClass());
#endif
}

void FModularTestToolsetModule::ShutdownModule()
{
#if WITH_MODULAR_TEST_RUNNER
	UToolsetRegistry::UnregisterToolsetClass(UModularTestToolset::StaticClass());
#endif
}

IMPLEMENT_MODULE(FModularTestToolsetModule, ModularTestToolset)