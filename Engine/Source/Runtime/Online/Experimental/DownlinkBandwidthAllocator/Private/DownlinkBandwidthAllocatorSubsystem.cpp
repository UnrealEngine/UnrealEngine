// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "DownlinkBandwidthServiceConfig.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameDelegates.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Templates/SharedPointer.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DownlinkBandwidthAllocatorSubsystem)

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthAllocator);

namespace BAGlobals
{
	// a temporary cvar to assist with testing until the final conversion for the system has occured
	static bool GAddTestConfigurationForIAX = false;
	static FAutoConsoleVariableRef CVarAddTestConfigurationForIAX(
		TEXT("net.BA.AddTestingIAXService"),
		GAddTestConfigurationForIAX,
		TEXT("If true, Bandwidth Allocator will add a hard-coded testing configuration for IAX to unblock testing."),
		ECVF_Default);
}

UDownlinkBandwidthAllocatorSubsystem* UDownlinkBandwidthAllocatorSubsystem::Get(const UWorld* World)
{
	if (!GEngine || !World || World->GetNetMode() == NM_DedicatedServer)
	{
		return nullptr;
	}

	return GEngine->GetEngineSubsystem<UDownlinkBandwidthAllocatorSubsystem>();
}

bool UDownlinkBandwidthAllocatorSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}

	// Only create an instance if there is no game-side override implementation
	TArray<UClass*> ChildClasses;
	GetDerivedClasses(GetClass(), ChildClasses, false);
	if (ChildClasses.Num() > 0)
	{
		return false;
	}

	return Super::ShouldCreateSubsystem(Outer);
}

void UDownlinkBandwidthAllocatorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	check(IsInGameThread());

	if (GIsEditor)
	{
		#if WITH_EDITOR
			PIEStartedHandle = FWorldDelegates::OnPIEStarted.AddUObject(this, &UDownlinkBandwidthAllocatorSubsystem::HandlePIEStarted);
			EndPlayMapHandle = FGameDelegates::Get().GetEndPlayMapDelegate().AddUObject(this, &UDownlinkBandwidthAllocatorSubsystem::HandleEndPlayMap);
		#endif // WITH_EDITOR
	}
	else
	{
		ActivateAllocator();
	}
}

#if WITH_EDITOR
void UDownlinkBandwidthAllocatorSubsystem::HandlePIEStarted(UGameInstance* GameInstance)
{
	// the DS and later PIE clients should not trigger additional activations
	if (!GameInstance || GameInstance->IsDedicatedServerInstance() || bAllocatorActive)
	{
		return;
	}

	ActivateAllocator();
}

void UDownlinkBandwidthAllocatorSubsystem::HandleEndPlayMap()
{
	if (!bAllocatorActive)
	{
		return;
	}

	UE_LOGF(LogDownlinkBandwidthAllocator, Log, "PIE session ended, tearing down allocator");
	DeactivateAllocator();
}
#endif // WITH_EDITOR

void UDownlinkBandwidthAllocatorSubsystem::Deinitialize()
{
	if (bAllocatorActive)
	{
		DeactivateAllocator();
	}

	if (GIsEditor)
	{
		#if WITH_EDITOR
			FWorldDelegates::OnPIEStarted.Remove(PIEStartedHandle);
			FGameDelegates::Get().GetEndPlayMapDelegate().Remove(EndPlayMapHandle);
		#endif // WITH_EDITOR
	}

	Super::Deinitialize();
}

void UDownlinkBandwidthAllocatorSubsystem::InitializeProcessState(FDownlinkBandwidthAllocatorInterface* BAInterface)
{
	if (!ensureMsgf(BAInterface, TEXT("Provided Bandwidth Allocator Interface was nullptr for %hs."), __FUNCTION__))
	{
		return;
	}

	// Temporary for establishing pass-thru for stage 1 of migration
	BindManagerFunctionalityForInitialization();

	FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get();
	if (BAManager)
	{
		BAManager->Initialize();
	}

	if (UClass* ConfigClass = UDownlinkBandwidthServiceConfig::StaticClass())
	{
		if (UDownlinkBandwidthServiceConfig* Config = ConfigClass->GetDefaultObject<UDownlinkBandwidthServiceConfig>())
		{
			Config->UpdateInterface();
		}
	}

	if (BAGlobals::GAddTestConfigurationForIAX)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData TestConfig;
		TestConfig.ServiceName = TEXT("HttpDispatcher");
		TestConfig.bActiveConnection = true;
		TestConfig.BandwidthThrottleLimitInKbps = 0;
		TestConfig.GuaranteedBandwidthInKbps = 0;
		TestConfig.InGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::LowPriority;
		TestConfig.IdleGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;

		BAInterface->InitiateAllocatorSignup(TestConfig);
	}

	BAInterface->PerformAllocatorSignupFromQueue();
	BAInterface->NotifyBandwidthAllocatorHasInitialized(true);
	bProcessStateInitialized = true;
}

void UDownlinkBandwidthAllocatorSubsystem::BindManagerFunctionalityForInitialization()
{
	FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get();
	FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface();

	if (!ensureMsgf(BAManager && BAInterface, TEXT("UDownlinkBandwidthAllocatorSubsystem::BindManagerFunctionalityForInitialization retrieved nullptr for either FDownlinkBandwidthManager or FDownlinkBandwidthAllocatorInterface.")))
	{
		// entering here means we have a real problem, and most likely the culprit is BindManagerFunctionalityForInitialization 
		// being called from somewhere other than UDownlinkBandwidthAllocatorSubsystem::InitializeProcessState
		return;
	}

	// Bind to handle Service Signup
	BAInterface->BindToAllocatorSignup([BAManager](UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& ServiceData)
		{
			UE::BandwidthManager::FManagedServiceConfigurableData BandwidthConfig;
			BandwidthConfig.BandwidthThrottleLimitInKbps = ServiceData.BandwidthThrottleLimitInKbps;
			BandwidthConfig.GuaranteedBandwidthInKbps = ServiceData.GuaranteedBandwidthInKbps;
			BandwidthConfig.InGameplayPriority = (UE::BandwidthManager::EBandwidthPriority)(uint8)ServiceData.InGameplayPriority;
			BandwidthConfig.IdleGameplayPriority = (UE::BandwidthManager::EBandwidthPriority)(uint8)ServiceData.IdleGameplayPriority;

			// Re-signup of a known service (e.g. config hotfix) refreshes its config rather than being ignored
			UE::BandwidthManager::FServiceHandleID ExistingService = BAManager->GetServiceHandleByName(ServiceData.ServiceName);
			if (ExistingService != UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
			{
				BAManager->UpdateServiceConfig(ExistingService, BandwidthConfig);
				return;
			}

			BAManager->RegisterMonitoredService(ServiceData.ServiceName, BandwidthConfig, ServiceData.bActiveConnection);
		});

	// Bind to update Service signup with callback funstion
	BAInterface->BindToBandwidthUpdateAssignment([BAManager](const FString& ServiceName, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->UpdateServiceAllocationCallback(CheckForExistingService, MoveTemp(AllocationCallback));
		});

	// Bind to update service active state
	BAInterface->ListenForServiceActiveStateUpdate([BAManager](const FString& ServiceName, const bool& bActiveState)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->SetActivationForService(CheckForExistingService, bActiveState);
		});

	// Bind to update service throttle limit
	BAInterface->ListenForServiceBandwidthThrottleLimitUpdate([BAManager](const FString& ServiceName, const int32& NewThrottleLimitKbps)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->UpdateServiceBandwidthThrottleLimit(CheckForExistingService, NewThrottleLimitKbps);
		});

	// Bind to update service guranteed bandwidth
	BAInterface->ListenForServiceGuaranteedBandwidthUpdate([BAManager](const FString& ServiceName, const int32& NewGuranteedBandwidthKbps)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->UpdateServiceGuaranteedAvailableBandwidth(CheckForExistingService, NewGuranteedBandwidthKbps);
		});

	// Bind to update service InGameplayPriority
	BAInterface->ListenForServiceInGameplayPriorityUpdate([BAManager](const FString& ServiceName, const UE::BandwidthAllocatorInterface::EBandwidthPriority& NewPriority)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->ChangeServicePriority(CheckForExistingService, (UE::BandwidthManager::EBandwidthPriority)(uint8)NewPriority, UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay);
		});

	// Bind to update service IdleGameplayPriority
	BAInterface->ListenForServiceIdleGameplayPriorityUpdate([BAManager](const FString& ServiceName, const UE::BandwidthAllocatorInterface::EBandwidthPriority& NewPriority)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->ChangeServicePriority(CheckForExistingService, (UE::BandwidthManager::EBandwidthPriority)(uint8)NewPriority, UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay);
		});

	// Bind to update service When Manager changes gameplay state
	BAManager->RegisterPriorityStateChangeCallback([BAInterface](UE::BandwidthManager::EBandwidthDistributionPriorityState NewManagerState)
		{
			BAInterface->OnChangeAllocatorStateChange((UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState)(uint8)NewManagerState);
		});

	// Bind to update manager on service deregister
	BAInterface->ListenForServiceDeregistration([BAManager](const FString& ServiceName)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->UnregisterMonitoredService(CheckForExistingService);
		});

	// Binds manager to update service utilization telemetry
	BAInterface->ListenForServiceBandwidthUtilization([BAManager](const FString& ServiceName, const int32& BandwidthUsedInKbps)
		{
			UE::BandwidthManager::FServiceHandleID CheckForExistingService = BAManager->GetServiceHandleByName(ServiceName);
			BAManager->UpdateServiceUtilizationBandwidth(CheckForExistingService, BandwidthUsedInKbps);
		});

	// Sets up callback for error tracking
	BAInterface->BindAllocatorErrorTracking([BAManager]()
		{
			BAManager->TrackAllocationErrors();
		});

	// Sets callback for gameplay prioritization state checking
	BAInterface->BindToGameplayPrioritizationCheck([BAManager]()
		{
			return BAManager->IsUsingGameplayPrioritization();
		});

	// Sets callback to check if a service is registered
	BAInterface->BindToCheckServiceRegistration([BAManager](const FString& ServiceName)
		{
			return UE_INVALID_BANDWIDTH_SERVICE_HANDLE != BAManager->GetServiceHandleByName(ServiceName);
		});

	// Sets additional entry point to query Last Bandwdith Measurement Time, if accessor does not have access to a game instance
	BAInterface->BindToRequestLastBandwidthMeasurementTime([BAManager]()
		{
			if (BAManager)
			{
				return BAManager->GetLastMeasurementTimeSec();
			}

			return 0.0;
		});
}

void UDownlinkBandwidthAllocatorSubsystem::UnbindInterfaceListener()
{
	if (InterfaceRegistrationHandle.IsValid())
	{
		// The registered event is broadcast under this lock, so take it to serialize against concurrent registrations
		IModularFeatures::FScopedLockModularFeatureList ModularFeatureLock;
		FDownlinkBandwidthAllocatorInterface::UnBindFromInterfaceCreationCheck(InterfaceRegistrationHandle);
		InterfaceRegistrationHandle.Reset();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ActivateAllocator()
{
	if (bAllocatorActive)
	{
		return;
	}
	bAllocatorActive = true;

	if (FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface())
	{
		CompleteActivation(BAInterface);
		return;
	}

	if (!InterfaceRegistrationHandle.IsValid())
	{
		TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem> WeakThis(this);
		InterfaceRegistrationHandle = FDownlinkBandwidthAllocatorInterface::ListenForInterfaceCreation([WeakThis](const FName& FeatureName, IModularFeature* InFeature)
			{
				if (FeatureName != UE::BandwidthAllocatorInterface::BAModularFeatureInterfaceName)
				{
					return;
				}

				// Broadcast runs under the modular feature lock, possibly off the game thread, and cannot remove its own binding.
				// Defer all work to the next core tick on the game thread.
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float) mutable
					{
						if (UDownlinkBandwidthAllocatorSubsystem* This = WeakThis.Get())
						{
							This->HandleInterfaceRegistered();
						}
						return false; // one-shot
					}));
			});
	}
}

void UDownlinkBandwidthAllocatorSubsystem::HandleInterfaceRegistered()
{
	check(IsInGameThread());

	// PIE may have ended, or an earlier tick may have completed activation
	if (!bAllocatorActive || bProcessStateInitialized)
	{
		return;
	}

	// Query again instead of using the broadcast pointer, which may be stale by now
	FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface();
	if (!BAInterface)
	{
		return; // listener stays bound for the next registration
	}

	UnbindInterfaceListener();
	CompleteActivation(BAInterface);
}

void UDownlinkBandwidthAllocatorSubsystem::CompleteActivation(FDownlinkBandwidthAllocatorInterface* BAInterface)
{
	InitializeProcessState(BAInterface);
	if (!bProcessStateInitialized)
	{
		return; // InitializeProcessState ensured on a null interface
	}

	if (!PreTickHandle.IsValid())
	{
		if (FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get())
		{
			PreTickHandle = BAManager->BindToPreTick([this]() { Tick(); });
		}
	}

	OnAllocatorInitialized();

	// make sure any pre-existing game instance are passed through
	const TIndirectArray<FWorldContext>& WorldContextsList = GEngine->GetWorldContexts();
	for (const FWorldContext& WorldContext : WorldContextsList)
	{
		if (WorldContext.WorldType == EWorldType::Game || WorldContext.WorldType == EWorldType::PIE)
		{
			HandleGameInstanceStarted(WorldContext.OwningGameInstance);
		}
	}

	GameInstanceStartHandle = FWorldDelegates::OnStartGameInstance.AddUObject(this, &UDownlinkBandwidthAllocatorSubsystem::HandleGameInstanceStarted);
}

void UDownlinkBandwidthAllocatorSubsystem::HandleGameInstanceStarted(UGameInstance* GameInstance)
{
	if (!GameInstance || GameInstance->IsDedicatedServerInstance())
	{
		return;
	}

	OnClientGameInstanceStarted(GameInstance);
}

void UDownlinkBandwidthAllocatorSubsystem::DeactivateAllocator()
{
	FWorldDelegates::OnStartGameInstance.Remove(GameInstanceStartHandle);

	if (PreTickHandle.IsValid())
	{
		if (FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get()) { BAManager->UnbindFromPreTick(PreTickHandle); }
		PreTickHandle.Reset();
		OnAllocatorDeinitialized();
	}

	UnbindInterfaceListener();

	if (FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface())
	{
		BAInterface->NotifyBandwidthAllocatorHasInitialized(false);
		BAInterface->ClearAllocatorBindings();
	}

	if (FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get())
	{
		BAManager->Shutdown();
	}

	bProcessStateInitialized = false;
	bAllocatorActive = false;
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfig, bool bAlsoUpdateDefinedConfig /*= false*/)
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		DBManager->SetDynamicConfig(DynamicConfig);
		if (bAlsoUpdateDefinedConfig)
		{
			DBManager->UpdateDefinedConfigFromDynamicConfig();
		}
	}
}

bool UDownlinkBandwidthAllocatorSubsystem::IsBandwidthMeasurementInProgress() const
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		return DBManager->IsMeasurementInProgress();
	}

	return false;
}

double UDownlinkBandwidthAllocatorSubsystem::GetLastCompletedBandwidthMeasurementTimeSec() const
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		return DBManager->GetLastMeasurementTimeSec();
	}

	return 0.0;
}

void UDownlinkBandwidthAllocatorSubsystem::RequestBandwidthMeasurement()
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		DBManager->RequestMeasurement();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::RecordGameplayBandwidthProtectionScoring(const UE::BandwidthManager::FGameplayBandwidthProtectionScoring& NewGameplayBandwidthScoring)
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		DBManager->RecordGameplayBandwidthProtectionScoring(NewGameplayBandwidthScoring);
	}
}

void UDownlinkBandwidthAllocatorSubsystem::SetDistributionGameplayState(UE::BandwidthManager::EBandwidthDistributionPriorityState State)
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		DBManager->SetDistributionGameplayState(State);
	}
}

FBandwidthAllocatorTelemetry UDownlinkBandwidthAllocatorSubsystem::GetTelemetrySnapshot() const
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		return DBManager->GetTelemetrySnapshot();
	}

	return FBandwidthAllocatorTelemetry();
}

void UDownlinkBandwidthAllocatorSubsystem::ResetTelemetryCounters()
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		DBManager->ResetTelemetryCounters();
	}
}

TArray<FBandwidthServiceSnapshot> UDownlinkBandwidthAllocatorSubsystem::GetServiceSnapshots() const
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		return DBManager->GetServiceSnapshots();
	}

	return TArray<FBandwidthServiceSnapshot>();
}

void UDownlinkBandwidthAllocatorSubsystem::ResetInternalState()
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		DBManager->ResetInternalState();
	}
}

int32 UDownlinkBandwidthAllocatorSubsystem::GetNumRegisteredServices() const
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (DBManager)
	{
		return DBManager->GetNumRegisteredServices();
	}
	
	return 0;
}

void UDownlinkBandwidthAllocatorSubsystem::SetReservedGameplayBandwidthCap()
{
	FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get();
	if (!DBManager)
	{
		return;
	}

	// collect first active local player
	// This is performed on Tick specifically to cover the edge case with multiple clients in PIE
	APlayerController* FirstLocalPC = nullptr;
	const TIndirectArray<FWorldContext>& WorldContextsList = GEngine->GetWorldContexts();
	for (const FWorldContext& WorldContext : WorldContextsList)
	{
		if (WorldContext.WorldType != EWorldType::Game && WorldContext.WorldType != EWorldType::PIE)
		{
			continue;
		}

		// GameInstance shouldn't be a problem but a sanitization check for the needed DS check after
		// PIE can have a nullptr for World though, so that is needed
		if (!WorldContext.OwningGameInstance || !WorldContext.World())
		{
			continue;
		}

		if (WorldContext.OwningGameInstance->IsDedicatedServerInstance())
		{
			continue;
		}

		if (ULocalPlayer* LocalClient = WorldContext.World()->GetFirstLocalPlayerFromController())
		{
			if (APlayerController* LocalPC = LocalClient->GetPlayerController(WorldContext.World()))
			{
				FirstLocalPC = LocalPC;
				break;
			}
		}
	}

	if (FirstLocalPC)
	{
		const int32 CurrentMaxRate = FirstLocalPC->GetMaxInternetClientRateInKbps();
		if (CurrentMaxRate != DBManager->ReservedGameplayBandwidthKbps)
		{
			DBManager->SetGameplayBandwidthCap(CurrentMaxRate);
		}
	}
}

void UDownlinkBandwidthAllocatorSubsystem::Tick()
{
	// This needs to be set before tick so gameplay allocations correctly reserve for replication
	SetReservedGameplayBandwidthCap();
}

