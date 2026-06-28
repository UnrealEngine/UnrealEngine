// Copyright Epic Games, Inc. All Rights Reserved.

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

	/** Subscribes each new driver's OnNetTokenStoreReady so we can register FGameplayTagTokenStore on it. */
	static void OnNetDriverCreated(UWorld* World, UNetDriver* NetDriver);

	/** Registers FGameplayTagTokenStore on the driver's NetTokenStore (Engine no longer references it). */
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
	NetDriver->OnNetTokenStoreReady().AddStatic(&FGameplayTagsModule::RegisterNetTokenDataStore);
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
