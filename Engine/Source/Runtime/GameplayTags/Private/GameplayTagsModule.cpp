// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayTagsModule.h"
#include "GameplayTagTokenStore.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Package.h"

FSimpleMulticastDelegate IGameplayTagsModule::OnGameplayTagTreeChanged;
FSimpleMulticastDelegate IGameplayTagsModule::OnTagSettingsChanged;

class FGameplayTagsModule : public IGameplayTagsModule
{
	// Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	// End IModuleInterface

	/** Registers FGameplayTagTokenStore on a new driver (immediately if its store is ready, else when it is). */
	static void OnNetDriverCreated(UWorld* World, UNetDriver* NetDriver);

	/** Registers FGameplayTagTokenStore on a driver's NetTokenStore (Engine no longer references it). */
	static void RegisterNetTokenDataStore(UNetDriver* NetDriver);

	FDelegateHandle OnNetDriverCreatedHandle;
};

IMPLEMENT_MODULE( FGameplayTagsModule, GameplayTags )
DEFINE_LOG_CATEGORY(LogGameplayTags);

void FGameplayTagsModule::StartupModule()
{
	// This will force initialization
	UGameplayTagsManager::Get();

	OnNetDriverCreatedHandle = FWorldDelegates::OnNetDriverCreated.AddStatic(&FGameplayTagsModule::OnNetDriverCreated);
}

void FGameplayTagsModule::OnNetDriverCreated(UWorld* World, UNetDriver* NetDriver)
{
	if (NetDriver)
	{
		// The token store may already be created (e.g. Iris drivers), in which case OnNetTokenStoreReady
		// has already fired - register now. Otherwise register when it becomes ready.
		if (NetDriver->GetNetTokenStore())
		{
			RegisterNetTokenDataStore(NetDriver);
		}
		else
		{
			NetDriver->OnNetTokenStoreReady().AddStatic(&FGameplayTagsModule::RegisterNetTokenDataStore);
		}
	}
}

void FGameplayTagsModule::RegisterNetTokenDataStore(UNetDriver* NetDriver)
{
	if (UE::Net::FNetTokenStore* NetTokenStore = NetDriver->GetNetTokenStore())
	{
		if (!NetTokenStore->GetDataStore<UE::Net::FGameplayTagTokenStore>())
		{
			NetTokenStore->CreateAndRegisterDataStore<UE::Net::FGameplayTagTokenStore>();
		}
	}
}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
int32 GameplayTagPrintReportOnShutdown = 0;
static FAutoConsoleVariableRef CVarGameplayTagPrintReportOnShutdown(TEXT("GameplayTags.PrintReportOnShutdown"), GameplayTagPrintReportOnShutdown, TEXT("Print gameplay tag replication report on shutdown"), ECVF_Default );
#endif


void FGameplayTagsModule::ShutdownModule()
{
	FWorldDelegates::OnNetDriverCreated.Remove(OnNetDriverCreatedHandle);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (GameplayTagPrintReportOnShutdown)
	{
		UGameplayTagsManager::Get().PrintReplicationFrequencyReport();
	}
#endif

	UGameplayTagsManager::SingletonManager = nullptr;
}
