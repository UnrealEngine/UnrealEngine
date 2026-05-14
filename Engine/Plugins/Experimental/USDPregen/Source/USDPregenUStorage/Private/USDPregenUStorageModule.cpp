// Copyright Epic Games, Inc. All Rights Reserved.

#include "USDPregenUStorageModule.h"

#include "USDPregenUStoragePlugin.h"

#include "UsdPregenWrappers/StoragePluginRegistry.h"

#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

void FUSDPregenUStorageModule::StartupModule()
{
	UE::UsdPregen::FStoragePluginRegistry Registry =
		UE::UsdPregen::FStoragePluginRegistry::GetInstance();

	static const FString PluginName = "default_uobject";

	const bool bRegistered = Registry.RegisterFactory(
		PluginName,
		[](const FPregenStoragePluginOptions& Options) -> TSharedRef<UE::UsdPregen::IStorageInterface, ESPMode::ThreadSafe>
		{
			return MakeShared<UE::UsdPregen::FUsdPregenUStoragePlugin, ESPMode::ThreadSafe>(Options);
		}
	);

	ensureMsgf(
		bRegistered,
		TEXT("Failed to register USD Pregen storage plugin '%s'"),
		*PluginName
	);
}

void FUSDPregenUStorageModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FUSDPregenUStorageModule, USDPregenUStorage)