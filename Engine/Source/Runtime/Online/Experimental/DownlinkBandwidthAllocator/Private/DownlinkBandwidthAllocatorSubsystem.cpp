// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "DownlinkBandwidthServiceConfig.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/NetworkDelegates.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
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

TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem> UDownlinkBandwidthAllocatorSubsystem::ActiveInstance;
TArray<TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem>> UDownlinkBandwidthAllocatorSubsystem::RegisteredInstances;
FDelegateHandle UDownlinkBandwidthAllocatorSubsystem::InterfaceRegistrationHandle;
bool UDownlinkBandwidthAllocatorSubsystem::bProcessStateInitialized = false;

bool UDownlinkBandwidthAllocatorSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}

	// PIE dedicated server GameInstances live in the editor process, so IsRunningDedicatedServer() does not catch them
	const UGameInstance* GameInstance = Cast<UGameInstance>(Outer);
	if (GameInstance && GameInstance->IsDedicatedServerInstance())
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

	RegisteredInstances.Add(this);
	PendingNetGameConnectionCreatedHandle = FNetDelegates::OnPendingNetGameConnectionCreated.AddUObject(this, &ThisClass::HandlePendingNetGameConnectionCreated);

	if (!ActiveInstance.IsValid())
	{
		AcquireOwnership();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::Deinitialize()
{
	FNetDelegates::OnPendingNetGameConnectionCreated.Remove(PendingNetGameConnectionCreatedHandle);
	PendingNetGameConnectionCreatedHandle.Reset();

	RegisteredInstances.RemoveAll([this](const TWeakObjectPtr<ThisClass>& P) { return !P.IsValid() || P.Get() == this; });

	if (bIsOwner)
	{
		ReleaseOwnership();

		if (UDownlinkBandwidthAllocatorSubsystem* Successor = FindSuccessor(this))
		{
			UE_LOGF(LogDownlinkBandwidthAllocator, Log, "Handing off allocator ownership %ls -> %ls", *GetPathName(), *Successor->GetPathName());
			Successor->AcquireOwnership();
		}
		else
		{
			// Last instance: full process teardown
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
		}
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

UDownlinkBandwidthAllocatorSubsystem* UDownlinkBandwidthAllocatorSubsystem::FindSuccessor(const UDownlinkBandwidthAllocatorSubsystem* Excluding)
{
	for (TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem>& RegisteredSubsystem : UDownlinkBandwidthAllocatorSubsystem::RegisteredInstances)
	{
		if (!RegisteredSubsystem.IsValid())
		{
			continue;
		}

		UDownlinkBandwidthAllocatorSubsystem* ValidSubsystem = RegisteredSubsystem.Get();
		if (ValidSubsystem == Excluding)
		{
			continue;
		}

		// we want to return the first available instance that is not the excluded case
		return ValidSubsystem;
	}

	// covers the case if we are looking for a successor and the current owner is the last
	return nullptr;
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

void UDownlinkBandwidthAllocatorSubsystem::AcquireOwnership()
{
	ActiveInstance = this;
	bIsOwner = true;

	if (!bProcessStateInitialized)
	{
		if (FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface())
		{
			InitializeProcessState(BAInterface);
		}
		else if (!InterfaceRegistrationHandle.IsValid())
		{
			// Listener resolves the *current* owner, so it survives a handoff before the interface exists
			InterfaceRegistrationHandle = FDownlinkBandwidthAllocatorInterface::ListenForInterfaceCreation([](const FName& FeatureName, IModularFeature* InFeature)
				{
					if (FeatureName != UE::BandwidthAllocatorInterface::BAModularFeatureInterfaceName || bProcessStateInitialized) { return; }
					if (UDownlinkBandwidthAllocatorSubsystem* Owner = ActiveInstance.Get())
					{
						Owner->InitializeProcessState(static_cast<FDownlinkBandwidthAllocatorInterface*>(InFeature));
						Owner->AcquireOwnership(); // now runs the owner-level half

						// Removing a delegate mid-broadcast destroys the executing instance, so defer the unbind to the next core tick
						FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([ListenerHandle = InterfaceRegistrationHandle](float)
							{
								// Final teardown (or a later re-init) may already have removed or replaced the listener
								if (InterfaceRegistrationHandle == ListenerHandle)
								{
									UnbindInterfaceListener();
								}
								return false; // one-shot
							}));
					}
				});
			return;
		}
	}

	if (bProcessStateInitialized && !PreTickHandle.IsValid())
	{
		if (FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get())
		{
			PreTickHandle = BAManager->BindToPreTick([this]() { Tick(); });
		}
		OnAllocatorInitialized();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ReleaseOwnership()
{
	if (PreTickHandle.IsValid())
	{
		if (FDownlinkBandwidthManager* BAManager = FDownlinkBandwidthManager::Get()) { BAManager->UnbindFromPreTick(PreTickHandle); }
		PreTickHandle.Reset();
		OnAllocatorDeinitialized();
	}
	bIsOwner = false;
	ActiveInstance.Reset();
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

	if (UWorld* CurrentWorld = GetWorld())
	{
		if (ULocalPlayer* LocalClient = CurrentWorld->GetFirstLocalPlayerFromController())
		{
			if (APlayerController* LocalPC = LocalClient->GetPlayerController(CurrentWorld))
			{
				const int32 CurrentMaxRate = LocalPC->GetMaxInternetClientRateInKbps();
				if (CurrentMaxRate != DBManager->ReservedGameplayBandwidthKbps)
				{
					DBManager->SetGameplayBandwidthCap(CurrentMaxRate);
				}
			}
		}
	}
}

void UDownlinkBandwidthAllocatorSubsystem::Tick()
{
	// This needs to be set before tick so gameplay allocations correctly reserve for replication
	SetReservedGameplayBandwidthCap();
}

void UDownlinkBandwidthAllocatorSubsystem::HandlePendingNetGameConnectionCreated(UPendingNetGame* PendingNetGame)
{
	// The manager is shared by every game instance in the process, so only the owner resets it
	if (!bIsOwner)
	{
		return;
	}

	// The delegate is global, so ignore connections that other game instances start in PIE
	const FWorldContext* WorldContext = GEngine ? GEngine->GetWorldContextFromPendingNetGame(PendingNetGame) : nullptr;
	if (WorldContext == nullptr || WorldContext->OwningGameInstance != GetGameInstance())
	{
		return;
	}

	if (FDownlinkBandwidthManager* DBManager = FDownlinkBandwidthManager::Get())
	{
		UE_LOGF(LogDownlinkBandwidthAllocator, Log, "Connecting to %ls, resetting per-server bandwidth state", *PendingNetGame->URL.ToString());
		DBManager->ResetForNewServerConnection();
	}
}
