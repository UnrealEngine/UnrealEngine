// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "ToolsetRegistry/Module.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

#include "AsyncFunctionResult/AsyncFunctionResultJsonConverter.h"
#include "ToolsetCore/ToolsetRegistrar.h"
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ToolsetAsyncFunctionResultJsonConverter.h"
#include "ToolsetRegistry/ToolsetRegistrarImpl.h"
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
	Registry->ManifestBaking = UE::ToolsetRegistry::EToolsetManifestBaking::Baked;

	Registrar = MakeUnique<UE::ToolsetRegistry::FToolsetRegistrarImpl>();
	IModularFeatures::Get().RegisterModularFeature(
		UE::Toolset::IToolsetRegistrar::ModularFeatureName, Registrar.Get());

	JsonConverter = TUniquePtr<UE::ToolsetRegistry::Internal::FToolsetAsyncFunctionResultJsonConverter>(
		new UE::ToolsetRegistry::Internal::FToolsetAsyncFunctionResultJsonConverter());
	IModularFeatures::Get().RegisterModularFeature(
		UE::AsyncFunctionResult::IAsyncFunctionResultJsonConverter::GetModularFeatureName(),
		JsonConverter.Get());
}


/*virtual*/ void FToolsetRegistryModule::ShutdownModule()
{
	// Unregister the feature before the registry it forwards to is destroyed, so nothing can
	// register into a half-destroyed registry.
	if (Registrar)
	{
		IModularFeatures::Get().UnregisterModularFeature(
			UE::Toolset::IToolsetRegistrar::ModularFeatureName, Registrar.Get());
		Registrar.Reset();
	}

	IModularFeatures::Get().UnregisterModularFeature(
		UE::AsyncFunctionResult::IAsyncFunctionResultJsonConverter::GetModularFeatureName(),
		JsonConverter.Get());
	JsonConverter.Reset();

	RegistriesToBake.Reset();
	Registry.Reset();
}


UE::ToolsetRegistry::FToolsetRegistry* FToolsetRegistryModule::GetRegistry()
{
	return Registry.Get();
}


void FToolsetRegistryModule::AddRegistryToBake(const TSharedRef<UE::ToolsetRegistry::FToolsetRegistry>& RegistryToBake)
{
	RegistriesToBake.RemoveAll([](const TWeakPtr<UE::ToolsetRegistry::FToolsetRegistry>& WeakRegistry)
	{
		return !WeakRegistry.IsValid();
	});
	RegistriesToBake.Add(RegistryToBake);
}


bool FToolsetRegistryModule::IsRegisteredInRegistryToBake(TNotNull<const UClass*> ToolsetClass) const
{
	const FString ToolsetName = UE::ToolsetRegistry::FFunctionLibraryToolset::GetToolsetClassName(ToolsetClass);
	if (Registry && Registry->Find(ToolsetName).IsValid())
	{
		return true;
	}
	for (const TWeakPtr<UE::ToolsetRegistry::FToolsetRegistry>& WeakRegistry : RegistriesToBake)
	{
		const TSharedPtr<UE::ToolsetRegistry::FToolsetRegistry> RegistryToBake = WeakRegistry.Pin();
		if (RegistryToBake && RegistryToBake->Find(ToolsetName).IsValid())
		{
			return true;
		}
	}
	return false;
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryModule, ToolsetRegistry);
DEFINE_LOG_CATEGORY(LogToolsetRegistry);
