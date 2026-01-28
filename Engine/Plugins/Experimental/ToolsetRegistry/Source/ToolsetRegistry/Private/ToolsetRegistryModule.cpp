// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistryModule.h"
#include "ToolsetRegistryToolCall.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryModule"


//
//  FToolsetRegistryModule
//


/*virtual*/ void FToolsetRegistryModule::StartupModule()
{
	UE::ToolsetRegistry::FObjectFunctionToolCall::Initialize();
}


/*virtual*/ void FToolsetRegistryModule::ShutdownModule()
{
	
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryModule, ToolsetRegistry);
DEFINE_LOG_CATEGORY(LogToolsetRegistry);