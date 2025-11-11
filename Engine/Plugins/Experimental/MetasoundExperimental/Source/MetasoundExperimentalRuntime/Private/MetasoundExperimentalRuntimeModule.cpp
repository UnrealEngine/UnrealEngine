// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundExperimentalRuntimeModule.h"

#include "MetasoundCatConversionNode.h"
#include "MetasoundCatDataSchemas.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "Modules/ModuleManager.h"

void FMetasoundExperimentalRuntimeModule::StartupModule()
{
	FModuleManager::Get().LoadModule("AudioExperimentalRuntime");
	Metasound::LoadPolymorphicDataSchemas();
	Metasound::RegisterCatConvertNode();
	
	METASOUND_REGISTER_ITEMS_IN_MODULE
}

void FMetasoundExperimentalRuntimeModule::ShutdownModule()
{
	METASOUND_UNREGISTER_ITEMS_IN_MODULE
}

METASOUND_IMPLEMENT_MODULE_REGISTRATION_LIST
IMPLEMENT_MODULE(FMetasoundExperimentalRuntimeModule, MetasoundExperimentalRuntime);

