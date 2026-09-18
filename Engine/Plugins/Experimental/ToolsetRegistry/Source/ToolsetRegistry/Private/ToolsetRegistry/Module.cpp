// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistry/Module.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

#include "AsyncFunctionResult/AsyncFunctionResultJsonConverter.h"
#include "ToolsetRegistry/ToolsetAsyncFunctionResultJsonConverter.h"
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

	JsonConverter = TUniquePtr<UE::ToolsetRegistry::Internal::FToolsetAsyncFunctionResultJsonConverter>(
		new UE::ToolsetRegistry::Internal::FToolsetAsyncFunctionResultJsonConverter());
	IModularFeatures::Get().RegisterModularFeature(
		UE::AsyncFunctionResult::IAsyncFunctionResultJsonConverter::GetModularFeatureName(),
		JsonConverter.Get());
}


/*virtual*/ void FToolsetRegistryModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(
		UE::AsyncFunctionResult::IAsyncFunctionResultJsonConverter::GetModularFeatureName(),
		JsonConverter.Get());
	JsonConverter.Reset();

	Registry.Reset();
}


UE::ToolsetRegistry::FToolsetRegistry* FToolsetRegistryModule::GetRegistry()
{
	return Registry.Get();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryModule, ToolsetRegistry);
DEFINE_LOG_CATEGORY(LogToolsetRegistry);
