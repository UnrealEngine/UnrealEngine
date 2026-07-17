// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIModuleToolset.h"

#include "BehaviorTreeToolset.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

/*virtual*/ void FAIModuleToolsetModule::StartupModule()
{
	UToolsetRegistry::RegisterToolsetClass(UBehaviorTreeToolset::StaticClass());
}

/*virtual*/ void FAIModuleToolsetModule::ShutdownModule()
{
	UToolsetRegistry::UnregisterToolsetClass(UBehaviorTreeToolset::StaticClass());
}

IMPLEMENT_MODULE(FAIModuleToolsetModule, AIModuleToolset);
DEFINE_LOG_CATEGORY(LogAIModuleToolset);
