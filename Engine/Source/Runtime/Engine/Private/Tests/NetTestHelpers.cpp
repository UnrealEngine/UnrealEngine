// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/NetTestHelpers.h"
#include "WorldTickDriver.h"

#include "CoreGlobals.h"
#include "Engine/NetworkObjectList.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/ChildConnection.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PackageMapClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMath.h"
#include "Kismet/GameplayStatics.h"
#include "Net/OnlineEngineInterface.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/Trace/NetTrace.h"

#include "Tickable.h"

#if WITH_EDITOR
#include "Settings/LevelEditorPlaySettings.h"
#endif

#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"

#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

namespace UE::Net
{

FScopedNetEmulationOverride::FScopedNetEmulationOverride(UNetDriver* InNetDriver, const FPacketSimulationSettings& InSettings)
	: WeakNetDriver(InNetDriver)
#if DO_ENABLE_NET_TEST
	, SavedSettings(InNetDriver->PacketSimulationSettings)
#endif
{
#if DO_ENABLE_NET_TEST
	InNetDriver->PacketSimulationSettings = InSettings;
	InNetDriver->OnPacketSimulationSettingsChanged();
#else
	ensureMsgf(false, TEXT("FScopedNetEmulationOverride will have no effect since DO_ENABLE_NET_TEST is not defined."));
#endif
}

FScopedNetEmulationOverride::~FScopedNetEmulationOverride()
{
#if DO_ENABLE_NET_TEST
	UNetDriver* NetDriver = WeakNetDriver.Get();
	if (ensureMsgf(NetDriver, TEXT("~FScopedNetEmulationOverride: WeakNetDriver is invalid.")))
	{
		NetDriver->PacketSimulationSettings = SavedSettings;
		NetDriver->OnPacketSimulationSettingsChanged();
	}
#endif
}

#if WITH_EDITOR

bool IsClientConnected(FTestWorldInstance& Instance)
{
	UNetDriver* NetDriver = Instance.GetNetDriver();
	if (NetDriver && NetDriver->ServerConnection)
	{
		if (NetDriver->ServerConnection->GetConnectionState() == USOCK_Open)
		{
			return true;
		}

		for (UChildConnection* ChildConnection : NetDriver->ServerConnection->Children)
		{
			if (ChildConnection->GetConnectionState() != USOCK_Open)
			{
				return false;
			}
		}
	}

	return false;
}

bool IsServerConnected(FTestWorldInstance& Instance)
{
	UNetDriver* NetDriver = Instance.GetNetDriver();
	if (NetDriver)
	{
		for (UNetConnection* Connection : NetDriver->ClientConnections)
		{
			if (Connection->GetConnectionState() != USOCK_Open)
			{
				return false;
			}

			for (UChildConnection* ChildConnection : Connection->Children)
			{
				if (ChildConnection->GetConnectionState() != USOCK_Open)
				{
					return false;
				}
			}
		}

		return true;
	}

	return false;
}

FTestWorldInstance::FInstanceParams FTestWorldInstance::MakeHostParams(const FTestWorldEngineParams& InEngineParams)
{
	FInstanceParams Params;
	Params.PIEParameters.bSimulateInEditor = false;
	Params.PIEParameters.bAnyBlueprintErrors = false;
	Params.PIEParameters.bStartInSpectatorMode = false;
	Params.PIEParameters.bIsPrimaryPIEClient = false;
	Params.PIEParameters.WorldFeatureLevel = ERHIFeatureLevel::Num;
	Params.PIEParameters.EditorPlaySettings = nullptr;
	Params.PIEParameters.OverrideMapURL = TEXT("/Engine/Maps/Entry"); // always start from an empty map. Otherwise it will clone the current editor map to start the server in.
	Params.GameInstanceClass = InEngineParams.GameInstanceClass;

	return Params;
}

FTestWorldInstance FTestWorldInstance::CreateAndBrowse(const TCHAR* InURL, const FTestWorldEngineParams& InEngineParams, const FInstanceParams& Params)
{
	const bool bPrevShouldUseIrisReplication = ShouldUseIrisReplication();
	if (InEngineParams.ReplicationSystem == EReplicationSystem::Iris)
	{
		SetUseIrisReplication(true);
	}
	else if (InEngineParams.ReplicationSystem == EReplicationSystem::Generic)
	{
		SetUseIrisReplication(false);
	}

	FTestWorldInstance NewInstance(Params);

	{
		// If something calls a Function during initialization of this world it needs to have the PIE instance ID accurate or cleared, see UEngine::GetGlobalFunctionCallspace where GetCurrentPlayWorld is called.
		FScopedNetTestPIERestoration PieScope;
		UE::SetPlayInEditorID(-1);

		FURL LocalURL(nullptr, InURL, TRAVEL_Absolute);
		FString BrowseError;
		const EBrowseReturnVal::Type Result = GEngine->Browse(*NewInstance.GameInstance->GetWorldContext(), LocalURL, BrowseError);
		NewInstance.bIsLoaded = (Result == EBrowseReturnVal::Success);
	}

	if (InEngineParams.ReplicationSystem != EReplicationSystem::Default)
	{
		SetUseIrisReplication(bPrevShouldUseIrisReplication);
	}

	return NewInstance;
}

FTestWorldInstance FTestWorldInstance::CreateServer(const TCHAR* InURL, const FTestWorldEngineParams& InEngineParams)
{
	FInstanceParams Params = MakeHostParams(InEngineParams);
	Params.PIEParameters.bRunAsDedicated = true;
	Params.PIEParameters.NetMode = PIE_ListenServer;

	return CreateAndBrowse(InURL, InEngineParams, Params);
}

FTestWorldInstance FTestWorldInstance::CreateStandalone(const TCHAR* InURL, const FTestWorldEngineParams& InEngineParams)
{
	FInstanceParams Params = MakeHostParams(InEngineParams);
	Params.PIEParameters.bRunAsDedicated = false;
	Params.PIEParameters.NetMode = PIE_Standalone;

	return CreateAndBrowse(InURL, InEngineParams, Params);
}

FTestWorldInstance FTestWorldInstance::CreateClient(int32 ServerPort, int32 NumLocalPlayers, const FTestWorldEngineParams& InEngineParams)
{
    //Note: ReplicationSystem param is ignored because it is decided when connecting to the Server
	FInstanceParams Params;
	Params.PIEParameters.bSimulateInEditor = false;
	Params.PIEParameters.bAnyBlueprintErrors = false;
	Params.PIEParameters.bStartInSpectatorMode = false;
	Params.PIEParameters.bRunAsDedicated = false;
	Params.PIEParameters.bIsPrimaryPIEClient = false;
	Params.PIEParameters.WorldFeatureLevel = ERHIFeatureLevel::Num;
	Params.PIEParameters.EditorPlaySettings = nullptr;
	Params.PIEParameters.NetMode = PIE_Client;
	Params.GameInstanceClass = InEngineParams.GameInstanceClass;

	FTestWorldInstance NewInstance(Params);

	FWorldContext* ClientWorldContext = NewInstance.GameInstance->GetWorldContext();

	UGameViewportClient* ViewportClient = NewObject<UGameViewportClient>(GEngine, GEngine->GameViewportClientClass);
	ViewportClient->Init(*ClientWorldContext, NewInstance.GameInstance);
	ClientWorldContext->GameViewport = ViewportClient;

	FString OutCreatePlayerError;
	ViewportClient->SetupInitialLocalPlayer(OutCreatePlayerError);
	{
		// If something calls a Function during initialization of this world it needs to have the PIE instance ID accurate or cleared, see UEngine::GetGlobalFunctionCallspace where GetCurrentPlayWorld is called.
		FScopedNetTestPIERestoration PieScope;
		UE::SetPlayInEditorID(-1);
		GEngine->BrowseToDefaultMap(*ClientWorldContext);

		FString ClientURLString = FString::Format(TEXT("127.0.0.1:{0}"), { ServerPort });

		FURL ClientURL(nullptr, *ClientURLString, TRAVEL_Absolute);
		FString ClientBrowseError;
		const EBrowseReturnVal::Type Result = GEngine->Browse(*ClientWorldContext, ClientURL, ClientBrowseError);
		NewInstance.bIsLoaded = (Result == EBrowseReturnVal::Success);
	}

	for (int32 LocalPlayerIndex = 1; LocalPlayerIndex < NumLocalPlayers; LocalPlayerIndex++)
	{
		FString Error;
		NewInstance.GameInstance->CreateLocalPlayer(LocalPlayerIndex, Error, true);
	}

	return NewInstance;
}

FTestWorldInstance FTestWorldInstance::CreateProxy()
{
	FInstanceParams Params;
	Params.PIEParameters.bSimulateInEditor = false;
	Params.PIEParameters.bAnyBlueprintErrors = false;
	Params.PIEParameters.bStartInSpectatorMode = false;
	Params.PIEParameters.bRunAsDedicated = true;
	Params.PIEParameters.bIsPrimaryPIEClient = false;
	Params.PIEParameters.WorldFeatureLevel = ERHIFeatureLevel::Num;
	Params.PIEParameters.EditorPlaySettings = nullptr;
	Params.PIEParameters.NetMode = PIE_ListenServer;
	Params.PIEParameters.OverrideMapURL = TEXT("/Engine/Maps/Entry"); // always start from an empty map. Otherwise it will clone the current editor map to start the server in.

	FTestWorldInstance NewInstance(Params);

	FURL LocalURL(nullptr, TEXT("/Engine/Maps/Entry?listen?NetDriverDef=ProxyNetDriver"), TRAVEL_Absolute);
	FString BrowseError;
	GEngine->Browse(*NewInstance.GameInstance->GetWorldContext(), LocalURL, BrowseError);

	return NewInstance;
}

FTestWorldInstance::FTestWorldInstance(const FInstanceParams& Params)
{
	UClass* ResolvedClass = Params.GameInstanceClass ? Params.GameInstanceClass.Get() : UGameInstance::StaticClass();
	GameInstance = NewObject<UGameInstance>(GEngine, ResolvedClass);
	GameInstance->AddToRoot();

	GameInstance->InitializeForPlayInEditor(FindUnusedPIEInstance(), Params.PIEParameters);

	FWorldContext* WorldContext = GameInstance->GetWorldContext();
}

FTestWorldInstance& FTestWorldInstance::operator=(FTestWorldInstance&& Other)
{
	if (this != &Other)
	{
		Shutdown();

		GameInstance = Other.GameInstance;
		bIsLoaded = Other.bIsLoaded;

		Other.GameInstance = nullptr;
		Other.bIsLoaded = false;
	}

	return *this;
}

FTestWorldInstance::~FTestWorldInstance()
{
	Shutdown();
}

void FTestWorldInstance::Shutdown()
{
	UWorld* World = GetWorld();
	FWorldContext* WorldContext = nullptr;

	if (World)
	{
		TGuardConsoleVariable<bool> CVarOverrideRPCSendWarnings(TEXT("net.Iris.EnableRPCSendWarnings"), false);
		World->EndPlay(EEndPlayReason::EndPlayInEditor);
	}

	if (GameInstance)
	{
		WorldContext = GetWorldContext();
		GameInstance->Shutdown();
		GameInstance->RemoveFromRoot();
	}
	
	if (World)
	{
		GEngine->ShutdownWorldNetDriver(World);

		// Cleanup online subsystems instantiated during test
		UOnlineEngineInterface* Online = UOnlineEngineInterface::Get();
		if (Online && WorldContext)
		{
			FName OnlineIdentifier = Online->GetOnlineIdentifier(*WorldContext);
			if (Online->DoesInstanceExist(OnlineIdentifier))
			{
				Online->ShutdownOnlineSubsystem(OnlineIdentifier);
				Online->DestroyOnlineSubsystem(OnlineIdentifier);
			}
		}

		constexpr bool bInformEngineOfDestroyedWorld = true;
		World->DestroyWorld(bInformEngineOfDestroyedWorld);
		GEngine->DestroyWorldContext(World);
	}
}

int32 FTestWorldInstance::FindUnusedPIEInstance()
{
	if (!GEngine)
	{
		return INDEX_NONE;
	}

	int32 MaxUsedPIEInstance = INDEX_NONE;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		MaxUsedPIEInstance = FMath::Max(MaxUsedPIEInstance, Context.PIEInstance);
	}

	return MaxUsedPIEInstance + 1;
}

FTestWorldInstance::FContext FTestWorldInstance::GetTestContext() const
{
	UReplicationSystem* RepSystem = GetNetDriver() ? GetNetDriver()->GetReplicationSystem() : nullptr;
	UObjectReplicationBridge* RepBridge  = RepSystem ? RepSystem->GetReplicationBridge() : nullptr;

	return FContext
	{ 
		.World = GetWorld(),
		.NetDriver = GetNetDriver(),
		.IrisRepSystem = RepSystem,
		.IrisRepBridge = RepBridge,
	};
}

UWorld* FTestWorldInstance::GetWorld() const
{
	return GameInstance ? GameInstance->GetWorld() : nullptr;
}

FWorldContext* FTestWorldInstance::GetWorldContext() const
{
	return GameInstance->GetWorldContext();
}

UNetDriver* FTestWorldInstance::GetNetDriver() const
{
	UWorld* World = GetWorld();
	return World ? World->GetNetDriver() : nullptr;
}

void FTestWorldInstance::Tick(float DeltaSeconds)
{
	GEngine->TickWorldTravel(*GetWorldContext(), DeltaSeconds);
	if (UWorld* World = GetWorld())
	{
		// As the engine loops tick a world, so an installed world tick driver runs it; without one this is World->Tick
		UE::WorldTickDriver::TickWorldForContext(*GetWorldContext(), LEVELTICK_All, DeltaSeconds);
		World->UpdateLevelStreaming();
	}
}

int32 FTestWorldInstance::GetPort() const
{
	if (const UWorld* const World = GetWorld())
	{
		if (UNetDriver* const NetDriver = World->GetNetDriver())
		{
			if (NetDriver->GetLocalAddr().IsValid())
			{
				return NetDriver->GetLocalAddr()->GetPort();
			}
		}
	}

	return 0;
}

void FTestWorldInstance::LoadStreamingLevel(FName LevelName)
{
	FLatentActionInfo LoadLatentInfo;
	LoadLatentInfo.UUID = LevelStreamRequestUUID++;
	constexpr bool bMakeVisibleAfterLoad = true;
	constexpr bool bShouldBlockOnLoad = true;
	UGameplayStatics::LoadStreamLevel(GetWorld(), LevelName, bMakeVisibleAfterLoad, bShouldBlockOnLoad, LoadLatentInfo);
}

void FTestWorldInstance::UnloadStreamingLevel(FName LevelName)
{
	FLatentActionInfo UnloadLatentInfo;
	UnloadLatentInfo.UUID = LevelStreamRequestUUID++;
	constexpr bool bShouldBlockOnUnload = true;
	UGameplayStatics::UnloadStreamLevel(GetWorld(), LevelName, UnloadLatentInfo, bShouldBlockOnUnload);
}

//============================================================================
// FTestWorlds
//============================================================================

FTestWorlds::FTestWorlds(const FTestWorldEngineParams& InEngineParams)
	: Server(true)
	, EngineParams(InEngineParams)
{
	Server = FTestWorldInstance::CreateServer(TEXT("/Engine/Maps/Entry?listen?Game=/Script/Engine.GameMode"), EngineParams);
}

FTestWorlds::FTestWorlds(const FString& MapName, const FString& GameModeName, const FTestWorldEngineParams& InEngineParams)
	: Server(true)
	, EngineParams(InEngineParams)
{
	FString URL = FString::Printf(TEXT("%s?listen?Game=%s"), *MapName, *GameModeName);

	Server = FTestWorldInstance::CreateServer(*URL, EngineParams);
}

FTestWorlds::FTestWorlds(const TCHAR* ServerURL, const FTestWorldEngineParams& InEngineParams)
	: Server(true)
	, EngineParams(InEngineParams)
{
	Server = FTestWorldInstance::CreateServer(ServerURL, EngineParams);
}

FTestWorlds::~FTestWorlds()
{
}

void FTestWorlds::SetTickInSeconds(float TickInSeconds)
{
	TickDeltaSeconds = TickInSeconds;
}

bool FTestWorlds::CreateAndConnectClient()
{
	Clients.Emplace(FTestWorldInstance::CreateClient(Server.GetPort(), /*NumLocalPlayers*/ 1, EngineParams));
	const bool bConnected = WaitForClientConnect(Clients.Last());
	return bConnected;
}

int32 FTestWorlds::ConnectNewClient()
{
	Clients.Emplace(FTestWorldInstance::CreateClient(Server.GetPort(), /*NumLocalPlayers*/ 1, EngineParams));
	const bool bConnected = WaitForClientConnect(Clients.Last());
	return bConnected ? (Clients.Num()-1) : INDEX_NONE;
}

int32 FTestWorlds::FindClientIdFromWorld(const UWorld* ClientWorld) const
{
	const int32 Index = Clients.IndexOfByPredicate([ClientWorld](const FTestWorldInstance& ClientInstance)
	{
		return ClientInstance.GetWorld() == ClientWorld;
	});
	
	return Index;
}

FTestWorldInstance::FContext FTestWorlds::GetClientContext(int32 ClientId) const
{
	if (Clients.IsValidIndex(ClientId))
	{
		return Clients[ClientId].GetTestContext();
	}

	return {};
}

bool FTestWorlds::WaitForClientConnect(FTestWorldInstance& Client)
{
	bool bConnected = TickAllUntil([&Client]()
	{
		if (UWorld* World = Client.GetWorld())
		{
			APlayerController* PC = World->GetFirstPlayerController();
			return IsValid(PC) && (PC->GetLocalRole() == ROLE_AutonomousProxy);
		}
		return false;
	});

	if (bConnected)
	{
		OnClientConnected.Broadcast(Client);
		UE_NET_TRACE_UPDATE_INSTANCE(Client.GetNetDriver()->GetNetTraceId(), false, *Description);
	}

	return bConnected;
}

void FTestWorlds::SetDescription(const FString& InDescription)
{
	Description = InDescription;

#if UE_NET_TRACE_ENABLED
	if (Server.GetNetDriver())
	{
		UE_NET_TRACE_UPDATE_INSTANCE(Server.GetNetDriver()->GetNetTraceId(), true, *Description);
	}
	for (FTestWorldInstance& ClientIt : Clients)
	{
		if (ClientIt.GetNetDriver())
		{
			UE_NET_TRACE_UPDATE_INSTANCE(ClientIt.GetNetDriver()->GetNetTraceId(), false, *Description);
		}
	}
#endif
}

void FTestWorlds::TickAll(int32 NumTicks)
{
	PreTickAllDelegate.Broadcast();

	for (int32 i = 0; i < NumTicks; ++i)
	{
		InternalTickAll(TickDeltaSeconds);
		GFrameCounter++;
	}
}

static bool WantsPacketEmulation(const FTestWorlds::FTickParams& Params)
{
	return Params.bDropPackets || Params.NumFramesToDelay > 0;
}

/** Runs Tick with Params' packet drop / delay on every one of NetDrivers for that tick only, then puts each driver's earlier settings back. */
static void TickWithPacketParams(TConstArrayView<UNetDriver*> NetDrivers, const FTestWorlds::FTickParams& Params, TFunctionRef<void()> Tick)
{
#if DO_ENABLE_NET_TEST
	TArray<TUniquePtr<FScopedNetEmulationOverride>> Overrides;
	if (WantsPacketEmulation(Params))
	{
		for (UNetDriver* NetDriver : NetDrivers)
		{
			if (NetDriver == nullptr)
			{
				continue;
			}
			FPacketSimulationSettings Settings = NetDriver->PacketSimulationSettings;
			if (Params.bDropPackets)
			{
				Settings.PktLoss = 100;
			}
			if (Params.NumFramesToDelay > 0)
			{
				Settings.PktFrameDelay = Params.NumFramesToDelay;
			}
			Overrides.Add(MakeUnique<FScopedNetEmulationOverride>(NetDriver, Settings));
		}
	}
#endif
	Tick();
}

/** Without DO_ENABLE_NET_TEST a drop or delay can't be emulated, so the tick doesn't run at all. */
static bool CanTickWith(const FTestWorlds::FTickParams& Params)
{
#if !DO_ENABLE_NET_TEST
	if (WantsPacketEmulation(Params))
	{
		UE_LOGF(LogNet, Error, "FTestWorlds: dropping or delaying packets needs DO_ENABLE_NET_TEST");
		return false;
	}
#endif
	return true;
}

void FTestWorlds::TickServer()
{
	TickServer(FTickParams());
}

void FTestWorlds::TickClients()
{
	TickClients(FTickParams());
}

void FTestWorlds::TickServer(const FTickParams& Params)
{
	if (!CanTickWith(Params))
	{
		return;
	}

	/** The global ticks run inside the drop / delay too, so packets they send are covered. */
	TickWithPacketParams({ Server.GetNetDriver() }, Params, [this, &Params]()
	{
		if (Params.bTickGlobalSystems)
		{
			InternalPreGlobalTick(TickDeltaSeconds);
		}

		InternalTickServer(TickDeltaSeconds);

		if (Params.bTickGlobalSystems)
		{
			InternalPostGlobalTick(TickDeltaSeconds);
		}
	});
}

void FTestWorlds::TickClients(const FTickParams& Params)
{
	if (!CanTickWith(Params))
	{
		return;
	}

	TArray<UNetDriver*> ClientDrivers;
	for (const FTestWorldInstance& Client : Clients)
	{
		ClientDrivers.Add(Client.GetNetDriver());
	}

	/** Every client's drop / delay covers the whole call, global ticks included, as on the server. */
	TickWithPacketParams(ClientDrivers, Params, [this, &Params]()
	{
		if (Params.bTickGlobalSystems)
		{
			InternalPreGlobalTick(TickDeltaSeconds);
		}

		InternalTickClients(TickDeltaSeconds);

		if (Params.bTickGlobalSystems)
		{
			InternalPostGlobalTick(TickDeltaSeconds);
		}
	});
}

void FTestWorlds::TickClient(int32 ClientId, const FTickParams& Params)
{
	if (!Clients.IsValidIndex(ClientId) || !CanTickWith(Params))
	{
		return;
	}

	FTestWorldInstance& Client = Clients[ClientId];
	TickWithPacketParams({ Client.GetNetDriver() }, Params, [this, &Params, &Client]()
	{
		if (Params.bTickGlobalSystems)
		{
			InternalPreGlobalTick(TickDeltaSeconds);
		}

		InternalTickClient(Client, TickDeltaSeconds);

		if (Params.bTickGlobalSystems)
		{
			InternalPostGlobalTick(TickDeltaSeconds);
		}
	});
}

void FTestWorlds::TickGlobalSystems(TFunction<void()> UserTick)
{
	if (bInTickGlobalSystems)
	{
		if (UserTick)
		{
			UserTick();
		}
		return;
	}

	InternalPreGlobalTick(TickDeltaSeconds);
	bInTickGlobalSystems = true;
	if (UserTick)
	{
		UserTick();
	}
	bInTickGlobalSystems = false;
	InternalPostGlobalTick(TickDeltaSeconds);
}

void FTestWorlds::InternalPreGlobalTick(float DeltaTime)
{
	if (bInTickGlobalSystems)
	{
		return;
	}
	PreGlobalTickDelegate.Broadcast(DeltaTime);
}

void FTestWorlds::InternalPostGlobalTick(float DeltaTime)
{
	if (bInTickGlobalSystems)
	{
		return;
	}

	// Tick global systems not attached to any world
	FTickableGameObject::TickObjects(nullptr /*World*/, LEVELTICK_All, false /*IsPaused*/, DeltaTime);

	PostGlobalTickDelegate.Broadcast(DeltaTime);
}

void FTestWorlds::InternalTickAll(float DeltaTime)
{
	InternalPreGlobalTick(DeltaTime);

	InternalTickServer(DeltaTime);

	InternalTickClients(DeltaTime);

	InternalPostGlobalTick(DeltaTime);
}

void FTestWorlds::InternalTickServer(float DeltaTime)
{
	Server.Tick(DeltaTime);
}

void FTestWorlds::InternalTickClients(float DeltaTime)
{
	for (FTestWorldInstance& Client : Clients)
	{
		Client.Tick(DeltaTime);
	}
}

void FTestWorlds::InternalTickClient(FTestWorldInstance& Client, float DeltaTime)
{
	Client.Tick(DeltaTime);
}


void FTestWorlds::TickServerAndDrop()
{
	FTickParams Params;
	Params.bDropPackets = true;
	TickServer(Params);
}

void FTestWorlds::TickClientsAndDrop()
{
	FTickParams Params;
	Params.bDropPackets = true;
	TickClients(Params);
}

void FTestWorlds::TickServerAndDelay(uint32 NumFramesToDelay)
{
	FTickParams Params;
	Params.NumFramesToDelay = NumFramesToDelay;
	TickServer(Params);
}

void FTestWorlds::TickClientsAndDelay(uint32 NumFramesToDelay)
{
	FTickParams Params;
	Params.NumFramesToDelay = NumFramesToDelay;
	TickClients(Params);
}

 APlayerController* FTestWorlds::GetServerPlayerControllerOfClient(uint32 ClientIndex)
{
	if (Clients.IsValidIndex(ClientIndex) == false)
	{
		// No client exists for that index
		return nullptr;
	}

	int32 PlayerId = -1;
	// Get the unique info from the PlayerController on the client world
	{
		APlayerController* ClientPC = Clients[ClientIndex].GetWorld()->GetFirstPlayerController();
		if (!ClientPC || !ClientPC->PlayerState)
		{
			return nullptr;
		}

		PlayerId = ClientPC->PlayerState->GetPlayerId();
	}

	// Find the PlayerController on the server related to to this client
	UWorld* ServerWorld = Server.GetWorld();
	for (FConstPlayerControllerIterator PCIter = ServerWorld->GetPlayerControllerIterator(); PCIter; ++PCIter)
	{
		if (APlayerController* PC = PCIter->Get())
		{
			if (PC->PlayerState && PC->PlayerState->GetPlayerId() == PlayerId)
			{
				return PC;
			}
		}
	}

	return nullptr;
}

void FTestWorlds::MovePlayerToLocation(uint32 ClientIndex, const FVector& Location)
{
	if (Clients.IsValidIndex(ClientIndex) == false)
	{
		ensureMsgf(false, TEXT("No client exists for that index"));
		return;
	}

	APlayerController* ClientPC = GetServerPlayerControllerOfClient(ClientIndex);
	if (!ClientPC)
	{
		ensureMsgf(false, TEXT("No PlayerController found for this client"));
		return;
	}

	AActor* ViewTarget = ClientPC->GetViewTarget();
	ViewTarget->SetActorLocation(Location);
}

UObject* FTestWorlds::FindReplicatedObjectOnClient(UObject* ServerObject, uint32 ClientIndex) const
{
	using namespace UE::Net;

	if (ClientIndex == UINT32_MAX)
	{
		if (Clients.IsEmpty())
		{
			ensureMsgf(false, TEXT("%hs failed. No client world exist"), __FUNCTION__);
			return nullptr;
		}

		// Use the first client
		ClientIndex = 0;
	}

	if (!Clients.IsValidIndex(ClientIndex))
	{
		ensureMsgf(false, TEXT("FTestWorlds::FindReplicatedObjectOnClient received invalid ClientIndex: %u"), ClientIndex);
		return nullptr;
	}

	if (!ServerObject)
	{
		ensureMsgf(false, TEXT("Expected valid pointer"));
		return nullptr;
	}

	if (ServerObject->GetWorld() != Server.GetWorld() && ServerObject->GetOuter() != GetTransientPackage())
	{
		ensureMsgf(false, TEXT("FTestWorlds::FindReplicatedObjectOnClient received object %s not part of the Server world"), *GetFullNameSafe(ServerObject));
		return nullptr;
	}

	const FTestWorldInstance::FContext ServerContext = Server.GetTestContext();
	const FTestWorldInstance::FContext ClientContext = Clients[ClientIndex].GetTestContext();

	if (ServerContext.NetDriver->IsUsingIrisReplication())
	{
		const FNetRefHandle NetHandle = ServerContext.IrisRepBridge->GetReplicatedRefHandle(ServerObject);

		if (!NetHandle.IsValid())
		{
			ensureMsgf(false, TEXT("FTestWorlds::FindReplicatedObjectOnClient ServerObject: %s is not replicated."), *GetFullNameSafe(ServerObject));
			return nullptr;
		}

		return ClientContext.IrisRepBridge ? ClientContext.IrisRepBridge->GetReplicatedObject(NetHandle) : nullptr;
	}
	else
	{
		const FNetworkGUID NetGUID = ServerContext.NetDriver->GetNetGuidCache()->GetNetGUID(ServerObject);

		if (!NetGUID.IsValid())
		{
			ensureMsgf(false, TEXT("FTestWorlds::FindReplicatedObjectOnClient ServerObject: %s is not replicated."), *GetFullNameSafe(ServerObject));
			return nullptr;
		}

		return ClientContext.NetDriver->GetNetGuidCache()->GetObjectFromNetGUID(NetGUID, false);
	}
}

bool FTestWorlds::DoesReplicatedObjectExistOnClient(UObject* ServerObject, uint32 ClientIndex) const
{
	return IsValid(FindReplicatedObjectOnClient(ServerObject, ClientIndex));
}

bool FTestWorlds::IsServerObjectReplicated(const UObject* ServerObject) const
{
	using namespace UE::Net;

	if (ServerObject->GetWorld() != Server.GetWorld() && ServerObject->GetOuter() != GetTransientPackage())
	{
		ensureMsgf(false, TEXT("FTestWorlds::FindReplicatedObjectOnClient received object %s not part of the Server world"), *GetFullNameSafe(ServerObject));
		return false;
	}

	const FTestWorldInstance::FContext ServerContext = Server.GetTestContext();
	
	if (ServerContext.NetDriver->IsUsingIrisReplication())
	{
		const FNetRefHandle NetHandle = ServerContext.IrisRepBridge->GetReplicatedRefHandle(ServerObject);
		return NetHandle.IsValid();
	}
	else
	{
		const FNetworkGUID NetGUID = ServerContext.NetDriver->GetNetGuidCache()->GetNetGUID(ServerObject);
		return NetGUID.IsValid();
	}
}

//------------------------------------------------------------------------

template<typename ValueType>
static void RestoreCVarOverride(IConsoleVariable* Variable, ValueType SavedValue, EConsoleVariableFlags SavedPriority)
{
	if (Variable == nullptr)
	{
		return;
	}

	if (SavedPriority != ECVF_SetByConsole)
	{
		if (Variable->GetHistorySize() != 0)
		{
			Variable->Unset(ECVF_SetByConsole);
			return;
		}

		// A CVar backed by a getter and setter has no history to unset.
		Variable->ClearFlags(ECVF_SetByMask);
	}
	Variable->Set(SavedValue, SavedPriority);
}

FScopedCVarOverrideInt::FScopedCVarOverrideInt(const TCHAR* VariableName, int32 Value)
	: Variable(IConsoleManager::Get().FindConsoleVariable(VariableName, false /* false to avoid frequent find warnings */ ))
{
	if (Variable)
	{
		SavedValue = Variable->GetInt();
		SavedPriority = static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask);
		Variable->Set(Value, ECVF_SetByConsole /* Use highest priority so we override even console setters */);
	}
}

FScopedCVarOverrideInt::~FScopedCVarOverrideInt()
{
	RestoreCVarOverride(Variable, SavedValue, SavedPriority);
}

//------------------------------------------------------------------------

FScopedCVarOverrideFloat::FScopedCVarOverrideFloat(const TCHAR* VariableName, float Value)
: Variable(IConsoleManager::Get().FindConsoleVariable(VariableName, false /* false to avoid frequent find warnings */))
{
	if (Variable)
	{
		SavedValue = Variable->GetFloat();
		SavedPriority = static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask);
		Variable->Set(Value, ECVF_SetByConsole /* Use highest priority so we override even console setters */);
	}
}

FScopedCVarOverrideFloat::~FScopedCVarOverrideFloat()
{
	RestoreCVarOverride(Variable, SavedValue, SavedPriority);
}


//------------------------------------------------------------------------

static TAutoConsoleVariable<int32> CVarNetTestUseInMemoryTransport(
	TEXT("net.Test.UseInMemoryTransport"),
	1,
	TEXT("When enabled, net test worlds route the GameNetDriver through the in-memory loopback transport for deterministic packet delivery. Set to 0 to run over real UDP loopback sockets."));

FScopedGameNetDriverOverride::FScopedGameNetDriverOverride()
{
	if (GEngine == nullptr || CVarNetTestUseInMemoryTransport.GetValueOnGameThread() == 0)
	{
		return;
	}

	// Proxy drivers must swap together with the game driver or the kernel and in-memory port namespaces mix
	const TPair<FName, FName> InMemoryDriverClasses[] = {
		{ NAME_GameNetDriver, FName("/Script/OnlineSubsystemUtils.InMemoryNetDriver") },
		{ FName("ProxyNetDriver"), FName("/Script/MultiServerReplication.InMemoryProxyNetDriver") },
		{ FName("ProxyBackendNetDriver"), FName("/Script/MultiServerReplication.InMemoryProxyBackendNetDriver") },
	};

	for (FNetDriverDefinition& Definition : GEngine->NetDriverDefinitions)
	{
		for (const TPair<FName, FName>& Override : InMemoryDriverClasses)
		{
			if (Definition.DefName == Override.Key)
			{
				// DriverClassNameFallback stays untouched so a missing driver class falls back to the real driver
				SavedDriverClassNames.Emplace(Definition.DefName, Definition.DriverClassName);
				Definition.DriverClassName = Override.Value;
				break;
			}
		}
	}
}

FScopedGameNetDriverOverride::~FScopedGameNetDriverOverride()
{
	if (SavedDriverClassNames.IsEmpty() || GEngine == nullptr)
	{
		return;
	}

	for (FNetDriverDefinition& Definition : GEngine->NetDriverDefinitions)
	{
		for (const TPair<FName, FName>& Saved : SavedDriverClassNames)
		{
			if (Definition.DefName == Saved.Key)
			{
				Definition.DriverClassName = Saved.Value;
				break;
			}
		}
	}
}

//------------------------------------------------------------------------

FScopedTestSettings::FScopedTestSettings()
	: AddressResolutionDisabled(TEXT("net.IpConnectionDisableResolution"), 1)
	, BandwidthThrottlingDisabled(TEXT("net.DisableBandwithThrottling"), 1)
	, RepGraphBandwidthThrottlingDisabled(TEXT("Net.RepGraph.DisableBandwithLimit"), 1)
	, RandomNetUpdateDelayDisabled(TEXT("net.DisableRandomNetUpdateDelay"), 1)
	, GameplayDebuggerDisabled(TEXT("GameplayDebugger.AutoCreateGameplayDebuggerManager"), 0)
	, SendTasksDisabled(TEXT("net.IpConnectionUseSendTasks"), 0)
	, ReceiveThreadDisabled(TEXT("net.IpNetDriverUseReceiveThread"), 0)
#if WITH_EDITOR
	, ClientsShareAudioDevice(TEXT("au.ForcePieClientsToShareAudio"), 1)
#endif
{
	NetDriverCreatedHandle = FWorldDelegates::OnNetDriverCreated.AddLambda([](UWorld* InWorld, UNetDriver* InNetDriver)
	{
		// Make sure NetDriver will tick every engine frame
		InNetDriver->MaxNetTickRate = 0;
	});
}

FScopedTestSettings::~FScopedTestSettings()
{
	FWorldDelegates::OnNetDriverCreated.Remove(NetDriverCreatedHandle);
}

//------------------------------------------------------------------------

FScopedNetTestPIERestoration::FScopedNetTestPIERestoration()
	: OldGWorld(GWorld)
	, OldPIEID(UE::GetPlayInEditorID())
	, OldGIsPlayInEditorWorld(GIsPlayInEditorWorld)
{

}

FScopedNetTestPIERestoration::~FScopedNetTestPIERestoration()
{
	GWorld = OldGWorld;
	UE::SetPlayInEditorID(OldPIEID);
	GIsPlayInEditorWorld = OldGIsPlayInEditorWorld;
}

#endif // WITH_EDITOR

} // end namespace UE::Net
