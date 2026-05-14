// Copyright Epic Games, Inc. All Rights Reserved.

#include "USDPregenUObjectStorageModule.h"

#include "USDPregenUObjectStoragePlugin.h"

#include "UsdPregenWrappers/StoragePluginRegistry.h"

#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

void FUSDPregenUObjectStorageModule::StartupModule()
{
	UE::UsdPregen::FStoragePluginRegistry Registry =
		UE::UsdPregen::FStoragePluginRegistry::GetInstance();

	static const FString PluginName = "uobject_storage";

	const bool bRegistered = Registry.RegisterFactory(
		PluginName,
		[](const FPregenStorageOptions& Options) -> TSharedRef<UE::UsdPregen::IStorageInterface, ESPMode::ThreadSafe>
		{
			return MakeShared<UE::UsdPregen::FUsdPregenUObjectStoragePlugin, ESPMode::ThreadSafe>(Options);
		}
	);

	ensureMsgf(
		bRegistered,
		TEXT("Failed to register USD Pregen storage plugin '%s'"),
		*PluginName
	);
}

void FUSDPregenUObjectStorageModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FUSDPregenUObjectStorageModule, USDPregenUObjectStorage)
