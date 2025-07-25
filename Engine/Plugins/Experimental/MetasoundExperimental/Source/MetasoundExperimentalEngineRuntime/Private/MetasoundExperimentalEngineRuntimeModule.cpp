// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundExperimentalEngineRuntimeModule.h"

#include "MetasoundDataTypeRegistrationMacro.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

void FMetasoundExperimentalEngineRuntimeModule::StartupModule()
{
	FModuleManager::Get().LoadModule("AudioExperimentalRuntime");
	FMetasoundFrontendRegistryContainer::Get()->RegisterPendingNodes();
}

void FMetasoundExperimentalEngineRuntimeModule::ShutdownModule()
{
}
IMPLEMENT_MODULE(FMetasoundExperimentalEngineRuntimeModule, MetasoundExperimentalEngineRuntime);

//#if WITH_ENGINE
//#error ("Being linked with Engine")
//#endif //
