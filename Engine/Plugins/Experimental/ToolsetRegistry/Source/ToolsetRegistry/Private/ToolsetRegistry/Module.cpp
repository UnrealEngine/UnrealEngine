// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistry/Module.h"

#include "Modules/ModuleManager.h"

#include "ToolsetRegistry/ToolsetRegistry.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryModule"


//
//  FToolsetRegistryModule
//


FToolsetRegistryModule::FToolsetRegistryModule() = default;
FToolsetRegistryModule::~FToolsetRegistryModule() = default;


/*virtual*/ void FToolsetRegistryModule::StartupModule()
{
	Registry = TUniquePtr<UE::ToolsetRegistry::FToolsetRegistry>(
		new UE::ToolsetRegistry::FToolsetRegistry());
}


/*virtual*/ void FToolsetRegistryModule::ShutdownModule()
{
	Registry.Reset();
}


UE::ToolsetRegistry::FToolsetRegistry* FToolsetRegistryModule::GetRegistry()
{
	return Registry.Get();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryModule, ToolsetRegistry);
DEFINE_LOG_CATEGORY(LogToolsetRegistry);
