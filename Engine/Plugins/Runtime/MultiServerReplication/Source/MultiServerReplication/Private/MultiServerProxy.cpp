// Copyright Epic Games, Inc. All Rights Reserved.

#include "MultiServerProxy.h"
#include "UnrealEngine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/NetworkObjectList.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/CommandLine.h"
#include "Net/DataChannel.h"

DEFINE_LOG_CATEGORY_STATIC(LogNetProxy, Log, All);

FString LexToString(EProxyConnectionState State)
{
	switch (State)
	{
		case EProxyConnectionState::Disconnected:
			return FString(TEXT("Disconnected"));
		case EProxyConnectionState::ConnectingPrimary:
			return FString(TEXT("ConnectingPrimary"));
		case EProxyConnectionState::ConnectedPrimary:
			return FString(TEXT("ConnectedPrimary"));
		default:
			return FString(TEXT("Unknown"));
	}
}

FProxyNetGUIDCache::FProxyNetGUIDCache(UNetDriver* NetDriver) : FNetGUIDCache(NetDriver)
{

}

FNetworkGUID FProxyNetGUIDCache::AssignNewNetGUID_Server(UObject* Object)
{
	// The proxy's NetGUID cache does not assign NetGUIDs directly but rather looks up the corresponding
	// NetGUID for the object in the shared backend NetGUID cache - this cache is populated using state
	// replicated from the backend game servers which, in turn, have the authority to assign NetGUIDs.
	//
	// What this means is that this function can potentially return an invalid NetGUID or default NetGUID in 
	// certain cases where the object is not in the shared backend NetGUID cache.
	return LookupNetGUIDFromBackendCache(Object);
}

FNetworkGUID FProxyNetGUIDCache::AssignNewNetGUIDFromPath_Server(const FString& PathName, UObject* ObjOuter, UClass* ObjClass)
{
	ensureMsgf(0, TEXT("UProxyNetDriver does not support assinging NetGUIDs from a path."));
	return FNetworkGUID::GetDefault();
}

FNetworkGUID FProxyNetGUIDCache::LookupNetGUIDFromBackendCache(UObject *Object)
{
	UProxyNetDriver* ProxyNetDriver = Cast<UProxyNetDriver>(Driver);
	
	if (ensureMsgf(ProxyNetDriver, TEXT("FProxyNetGUIDCache is only intended to be used by UProxyNetDriver")))
	{
		TSharedPtr<FNetGUIDCache> BackendGuidCache = ProxyNetDriver->GetSharedBackendNetGuidCache();
		if (ensure(BackendGuidCache))
		{
			FNetworkGUID MatchingNetGUID = BackendGuidCache->GetNetGUID(Object);
			if (MatchingNetGUID.IsValid())
			{
				// Catch cases where the NetGUID is already in the proxy cache.
				ensure(!GetNetGUID(Object).IsValid());

				UE_LOG(LogNetProxy, Log, TEXT("NetGUID: Registering NetGUID %s for object %s found in the shared NetGUID cache."), *MatchingNetGUID.ToString(), *Object->GetName());
				RegisterNetGUID_Server(MatchingNetGUID, Object);
				return MatchingNetGUID;
			}
			else
			{
				// This function is using UObject::IsNameStableForNetworking() instead of FNetGUIDCache::IsDynamicObject(), because IsDynamicObject() considers if the outer object 
				// has an absolute path which might not be the case if Object is a static object component (e.g. render mesh) for a dynamic object (e.g. pawns and characters).
				if (ensureMsgf(Object->IsNameStableForNetworking(), TEXT("NetGUID: Failed to find a NetGUID for dynamic object %s in the shared NetGUID cache."), *Object->GetName()))
				{
					// This can occur when the proxy receives an RPC from the client with an RPC argument that is a static object reference. In this case the proxy 
					// hasn't heard about this object from the game server yet so it wouldn't know the NetGUID. Since static object references use a path rather than
					// a NetGUID the object will still be successfully found by the package map and forwarded to the game server.
					UE_LOG(LogNetProxy, Log, TEXT("NetGUID: Static object %s in not in the shared NetGUID cache yet."), *Object->GetName());
					return FNetworkGUID::GetDefault();
				}
			}
		}
	}

	return FNetworkGUID();
}

FProxyBackendNetGUIDCache::FProxyBackendNetGUIDCache(UNetDriver* NetDriver) : FNetGUIDCache(NetDriver)
{

}

bool FProxyBackendNetGUIDCache::IsNetGUIDAuthority() const
{
	// The backend NetGUID cache will always not be a GUID authority (i.e. it won't assign new GUIDs). This
	// is required because the default implementation queries the associated NetDriver which will be UProxyNetDriver
	// and a listening server (i.e. this function would return true).
	return false;
}

void UGameServerNotify::NotifyAcceptedConnection(class UNetConnection* Connection)
{

}

EAcceptConnection::Type UGameServerNotify::NotifyAcceptingConnection()
{
	return EAcceptConnection::Accept;
}

bool UGameServerNotify::NotifyAcceptingChannel(class UChannel* Channel)
{
	return true;
}

void UGameServerNotify::NotifyControlMessage(UNetConnection* GameServerConnection, uint8 MessageType, class FInBunch& Bunch)
{
	Super::NotifyControlMessage(GameServerConnection, MessageType, Bunch);

	if (MessageType == NMT_Welcome)
	{
		// The default implementation of UPendingNetGame will only send the join request to the server when the level
		// has loaded. Since the proxy is not currently dependent on loading levels we just send the join request 
		// when receiving the welcome message to shortcut this logic.
		SendJoinWithFlags(Flags);
	}
}

void UGameServerNotify::SetProxyNetDriver(TObjectPtr<class UProxyNetDriver> InProxyNetDriver)
{
	ProxyNetDriver = InProxyNetDriver;
}

void UGameServerNotify::SetFirstPlayer(TObjectPtr<ULocalPlayer> Player)
{
	FirstPlayer = Player;
}

ULocalPlayer* UGameServerNotify::GetFirstGamePlayer()
{
	return FirstPlayer;
}

void UProxyListenerNotify::SetProxyNetDriver(TObjectPtr<class UProxyNetDriver> InProxyNetDriver)
{
	ProxyNetDriver = InProxyNetDriver;
}

void UProxyListenerNotify::NotifyAcceptedConnection(class UNetConnection* Connection)
{

}

EAcceptConnection::Type UProxyListenerNotify::NotifyAcceptingConnection()
{
	return EAcceptConnection::Accept;
}

bool UProxyListenerNotify::NotifyAcceptingChannel(class UChannel* Channel)
{
	return true;
}

void UProxyListenerNotify::NotifyControlMessage(UNetConnection* ProxyConnection, uint8 MessageType, class FInBunch& Bunch)
{
	check(ProxyNetDriver);

	// The NMT_Join message received by a proxy connection should trigger a connection to the backend game servers.
	if (MessageType == NMT_Join)
	{
		// For now, the primary game server is always the first registered game server.
		for (int32 Index = 0; Index < ProxyNetDriver->GetGameServerConnectionCount(); Index++)
		{
			UE::Net::EJoinFlags Flags = UE::Net::EJoinFlags::NoPawn;
			if (Index == ProxyNetDriver->PrimaryGameServerForNextClient)
			{
				EnumRemoveFlags(Flags, UE::Net::EJoinFlags::NoPawn);
			}
			ConnectToGameServer(ProxyConnection, ProxyNetDriver->PrimaryGameServerForNextClient, ProxyNetDriver->GetGameServerConnection(Index), Flags);
		}

		if (ProxyNetDriver->bCyclePrimaryGameServer)
		{
			ProxyNetDriver->PrimaryGameServerForNextClient = (ProxyNetDriver->PrimaryGameServerForNextClient + 1) % ProxyNetDriver->GetGameServerConnectionCount();
		}
	}
	else
	{
		// Forward all other connection messages onto the existing handshake logic.
		ProxyNetDriver->GetWorld()->NotifyControlMessage(ProxyConnection, MessageType, Bunch);
	}
}

void UProxyListenerNotify::ConnectToGameServer(UNetConnection* ProxyConnection, 
											   int32 GameServerConnectionStateIndex,
											   FGameServerConnectionState* GameServerConnectionState,
											   UE::Net::EJoinFlags Flags)
{
	ProxyNetDriver->ProxyConnectionState.Add(ProxyConnection, EProxyConnectionState::Disconnected);

	// If this is the first connection to the game server, instantiate the backend network driver that will manage all
	// connections from proxy connections to that server.
	if (GameServerConnectionState->NetDriver == nullptr)
	{
		// Acts as a unique identifier for dependency NetDrivers.
		static int32 GameServerDriverId = 0;

		GameServerConnectionState->World = ProxyNetDriver->GetWorld();
		GameServerConnectionState->NetDriverName = FName(*FString::Printf(TEXT("ProxyToGameServer-%d"), GameServerDriverId++));

		GEngine->CreateNamedNetDriver(ProxyNetDriver->GetWorld(), GameServerConnectionState->NetDriverName, "ProxyBackendNetDriver");
		GameServerConnectionState->NetDriver = Cast<UProxyBackendNetDriver>(GEngine->FindNamedNetDriver(GameServerConnectionState->World, GameServerConnectionState->NetDriverName));

		ensure(GameServerConnectionState->NetDriver);
		
		GameServerConnectionState->NetDriver->SetWorld(ProxyNetDriver->GetWorld());
		GameServerConnectionState->NetDriver->SetProxyNetDriver(ProxyNetDriver);
		GameServerConnectionState->NetDriver->GuidCache = ProxyNetDriver->GetSharedBackendNetGuidCache();

		UE_LOG(LogNetProxy, Log, TEXT("Created a Proxy Game Server NetDriver (name=%s, url=%s)"), *GameServerConnectionState->NetDriver->GetName(), *GameServerConnectionState->GameServerURL.ToString());
	}

	// Add a player to use on the game server.
	const FPlatformUserId GameServerClientId = FPlatformUserId::CreateFromInternalId(ProxyNetDriver->GetNextGameServerClientId());
	ULocalPlayer* NewPlayer = NewObject<ULocalPlayer>(GEngine, GEngine->LocalPlayerClass);
	ProxyNetDriver->GetWorld()->GetGameInstance()->AddLocalPlayer(NewPlayer, GameServerClientId);

	ProxyNetDriver->ProxyPlayerToProxyConnection.Add(NewPlayer, ProxyConnection);

	// The new player will use the same unique identifier as the incoming proxy connection so that it will be propogated up to 
	// the game servers through UNetConnection::PlayerId. This way each game server's incoming connection will have a PlayerId 
	// that corresponds to a client connected to the proxy.
	NewPlayer->SetCachedUniqueNetId(ProxyConnection->PlayerId);

	const uint32 ClientHandshakeId = ProxyNetDriver->GetNextClientHandshakeId();

	UNetConnection* GameServerConnection = GameServerConnectionState->NetDriver->ServerConnection;
	const bool bIsFirstGameServerConnection = (GameServerConnection == nullptr);
	if (bIsFirstGameServerConnection)
	{
		FURL URL = GameServerConnectionState->GameServerURL;
		
		const FString GameLoginOptions = NewPlayer->GetGameLoginOptions();
		if (!GameLoginOptions.IsEmpty())
		{
			URL.AddOption(*GameLoginOptions);
		}

		URL.AddOption(*FString::Printf(TEXT("HandshakeId=%u"), ClientHandshakeId));

		// Maybe this should be a control message since it changes the server setting (it's global driver setting).
		URL.AddOption(TEXT("AutonomousAsSimulated"));

		// Start the connection flow to the game server.
		GameServerConnectionState->GameServerNotify = NewObject<UGameServerNotify>();
		GameServerConnectionState->GameServerNotify->Initialize(URL);
		GameServerConnectionState->GameServerNotify->InitNetDriver(GameServerConnectionState->NetDriver);
		GameServerConnectionState->GameServerNotify->SetFirstPlayer(NewPlayer);
		GameServerConnectionState->GameServerNotify->SetProxyNetDriver(ProxyNetDriver);
		GameServerConnectionState->GameServerNotify->SetFlags(Flags);
		GameServerConnection = GameServerConnectionState->NetDriver->ServerConnection;

		// UNetDriver::Notify will be reset in UPendingNetGame above so it's important that we override
		// it here again to point to the proxy.
		GameServerConnectionState->NetDriver->Notify = GameServerConnectionState->GameServerNotify;

		UE_LOG(LogNetProxy, Log, TEXT("Connecting to game server: %s:%s -> %s (player=%s client_handshake_id=%u)"), 
			   *ProxyConnection->GetDriver()->GetName(), 
			   *ProxyConnection->GetName(),
			   *GameServerConnection->GetDriver()->GetName(),
			   *NewPlayer->GetName(),
			   ClientHandshakeId);
	}
	else
	{
		FGameServerSplitJoinRequest Request;
		Request.Player = NewPlayer;
		Request.Flags = Flags;
		Request.ClientHandshakeId = ClientHandshakeId;

		// The NMT_JoinSplit message can only be sent when the parent connection is open.
		if (GameServerConnectionState->NetDriver->ServerConnection->GetConnectionState() == USOCK_Open)
		{
			GameServerConnectionState->PendingSplitJoinRequests.Add(Request);
			ProxyNetDriver->FlushSplitJoinRequests(GameServerConnectionState);

			UE_LOG(LogNetProxy, Log, TEXT("Connecting to game server (multiplexed): %s:%s -> %s (player=%s client_handshake_id=%u"), 
				   *ProxyConnection->GetDriver()->GetName(), 
				   *ProxyConnection->GetName(),
				   *GameServerConnection->GetDriver()->GetName(),
				   *NewPlayer->GetName(),
				   Request.ClientHandshakeId);
		}
		else
		{
			GameServerConnectionState->PendingSplitJoinRequests.Add(Request);
	
			UE_LOG(LogNetProxy, Log, TEXT("Connecting to game server (queued multiplexed): %s:%s -> %s (player=%s client_handshake_id=%u)"), 
				   *ProxyConnection->GetDriver()->GetName(),
				   *ProxyConnection->GetName(),
				   *GameServerConnection->GetDriver()->GetName(),
				   *NewPlayer->GetName(),
				   Request.ClientHandshakeId);
		}
	}

	GameServerConnectionState->Players.Add(NewPlayer);
		
	// Associate this proxy connection with the parent game server connection when beginning the handshake because
	// the child connection hasn't been created yet. Once the handshake is complete, it's expected that this entry will
	// be updated with the new child connection.
	FMultiServerProxyInternalConnectionRoute Route;
	Route.ProxyConnection = ProxyConnection;
	Route.Player = NewPlayer;
	Route.ParentGameServerConnection = GameServerConnection;

	ProxyNetDriver->ClientHandshakeIdToInternalRoute.Add(ClientHandshakeId, Route);

	if (!EnumHasAllFlags(Flags, UE::Net::EJoinFlags::NoPawn))
	{
		ProxyNetDriver->RegisterPrimaryGameServer(ProxyConnection, NewPlayer, GameServerConnectionStateIndex);
	}

	ProxyNetDriver->ProxyConnectionState[ProxyConnection] = EProxyConnectionState::ConnectingPrimary;
}

void UProxyBackendNetConnection::HandleClientPlayer(APlayerController* NewPlayerController, UNetConnection* GameServerConnection)
{
	// This function is called when a PlayerController is replicated to the proxy from a game server and represents the finalization
	// of a connection to a primary or non-primary game server.

	ensure(GameServerConnection == this);

	UProxyBackendNetDriver* BackendNetDriver = Cast<UProxyBackendNetDriver>(Driver);
	if (ensure(BackendNetDriver))
	{
		BackendNetDriver->GetProxyNetDriver()->GameServerAssignPlayerController(this, GameServerConnection, NewPlayerController);
	}
}

void UProxyBackendChildNetConnection::HandleClientPlayer(APlayerController* NewPlayerController, UNetConnection* GameServerConnection)
{
	// This function is called when a PlayerController is replicated to the proxy from a game server and represents the finalization
	// of a connection to a primary or non-primary game server.

	ensure(GameServerConnection != this);

	UProxyBackendNetDriver* BackendNetDriver = Cast<UProxyBackendNetDriver>(Driver);
	if (ensure(BackendNetDriver))
	{
		BackendNetDriver->GetProxyNetDriver()->GameServerAssignPlayerController(this, GameServerConnection, NewPlayerController);
	}
}

void UProxyBackendNetDriver::SetProxyNetDriver(TObjectPtr<UProxyNetDriver> InProxyNetDriver)
{
	ProxyNetDriver = InProxyNetDriver;
}

TObjectPtr<UProxyNetDriver> UProxyBackendNetDriver::GetProxyNetDriver()
{
	return ProxyNetDriver;
}

bool UProxyBackendNetDriver::InitBase(bool bInitAsClient, FNetworkNotify* InNotify, const FURL& URL, bool bReuseAddressAndPort, FString& Error)
{
	bool bSuccess = Super::InitBase(bInitAsClient, InNotify, URL, bReuseAddressAndPort, Error);

	if (bSuccess)
	{
		NetConnectionClass = UProxyBackendNetConnection::StaticClass();

		// Don't allow any RPCs received game servers to be executed on the proxy.
		EnableExecuteRPCFunctions(false);
	}

	SetReplicateTransactionally(false);

	return bSuccess;
}

void UProxyBackendNetDriver::ForwardRemoteFunction(UObject* RootObject, UObject* SubObject, UFunction* Function, void* Parms)
{
	check(ProxyNetDriver);

	// This function is called when the proxy receives an RPC from a game server and will only forward the function on
	// to the frontend net driver if it is owned by a player that considers that game server the primary game server.

	AActor* OwningActor = Cast<AActor>(RootObject);
	if (!ensure(OwningActor != nullptr))
	{
		UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Ignoring %s on %s from game server %s because it has no owner."), *Function->GetName(), *RootObject->GetName(), *GetName());
		return;
	}

	// If the owner is a PlayerController it is one that represents a connection to a game server and must be mapped
	// to a PlayerController for an incoming proxy connection. If no such mapping exists it means that the RPC comes 
	// from a game server that isn't the primary game server.
	if (APlayerController* GameServerController = Cast<APlayerController>(OwningActor))
	{
		APlayerController* ProxyController = ProxyNetDriver->GetProxyControllerFromPrimaryGameServerController(GameServerController);
		if (ProxyController == nullptr)
		{
			UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Ignoring %s on %s from game server %s because it's owning game server controller %s cannot map to a proxy controller."), *Function->GetName(), *RootObject->GetName(), *GetName(), *GameServerController->GetName());
			return;
		}
		else
		{
			UE_LOG(LogNetProxy, VeryVerbose, TEXT("RPC: Remapping game server controller %s to proxy controller %s when forwarding RPC %s on %s."), *GameServerController->GetName(), *ProxyController->GetName(), *Function->GetName(), *RootObject->GetName());
		}

		OwningActor = ProxyController;
	}

	ULocalPlayer* OwningPlayer = Cast<ULocalPlayer>(OwningActor->GetNetOwningPlayerAnyRole());
	if (OwningPlayer == nullptr)
	{
		UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Ignoring %s on %s from game server %s because it's owning actor %s doesn't have an owning player."), *Function->GetName(), *RootObject->GetName(), *GetName(), *OwningActor->GetName());
		return;
	}

	UE_LOG(LogNetProxy, VeryVerbose, TEXT("RPC: Pre-forwarding %s on %s from game server %s to proxy connection."), *Function->GetName(), *OwningActor->GetName(), *GetName());

	// The OwningActor actor will be associated with a connection (the return value of AActor::GetNetConnection()) to the backend game server, but
	// when UProxyNetDriver::InternalProcessRemoteFunction() is called the owning player will be used to lookup the actual proxy connection to
	// forward the RPC.
	ProxyNetDriver->ProcessRemoteFunction(OwningActor, Function, Parms, static_cast<FOutParmRec*>(nullptr), static_cast<FFrame*>(nullptr), SubObject);
}

bool UProxyBackendNetDriver::ShouldSkipRepNotifies() const
{
	return true;
}

UChildConnection* UProxyBackendNetDriver::CreateChild(UNetConnection* Parent)
{
	UChildConnection* Child = NewObject<UProxyBackendChildNetConnection>();
	Child->InitChildConnection(this, Parent);
	Parent->Children.Add(Child);
	return Child;
}


void UProxyBackendNetDriver::InternalProcessRemoteFunction(
	class AActor* Actor,
	class UObject* SubObject,
	class UNetConnection* Connection,
	class UFunction* Function,
	void* Parms,
	FOutParmRec* OutParms,
	FFrame* Stack,
	bool bIsServer)
{
	bool bShouldForwardRPC = true;

	// If the sub-object is not owned by the actor, attempt to find an component in that actor that matches the same type.
	// This logic assumes that an actor only has one component of a given type and will fail if that assumption is incorrect.
	if (UActorComponent* SubObjectAsActorComponent = Cast<UActorComponent>(SubObject))
	{
		if (SubObjectAsActorComponent->GetOwner() != Actor)
		{
			int32 MatchingComponents = 0;
			UActorComponent* MappedActorComponent = SubObjectAsActorComponent;

			for (UActorComponent* ActorComponent : Actor->GetComponents())
			{
				if (ActorComponent->GetClass() == SubObjectAsActorComponent->GetClass())
				{
					MappedActorComponent = ActorComponent;
					MatchingComponents++;

					UE_LOG(LogNetProxy, VeryVerbose, TEXT("RPC: Remapping sub-object %s to sub-object %s in actor %s"),
						*SubObjectAsActorComponent->GetName(),
						*MappedActorComponent ->GetName(),
						*Actor->GetName());
				}
			}

			if (MappedActorComponent->GetOwner() != Actor)
			{
				bShouldForwardRPC = false;

				UE_LOG(LogNetProxy, Warning, TEXT("RPC: Unable map sub-object %s to actor %s"),
					   *SubObjectAsActorComponent->GetName(),
					   *Actor->GetName());
			}

			// Detect an actor with two components of the same type.
			else if (MatchingComponents > 1)
			{
				bShouldForwardRPC = false;

				UE_LOG(LogNetProxy, Warning, TEXT("RPC: Found an actor %s with more than one component %s."), *Actor->GetName(), *SubObject->GetName());
			}
			else
			{
				SubObject = MappedActorComponent;
			}
		}
	}

	if (bShouldForwardRPC)
	{
		UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Forwarding %s on %s (owner:%s sub-object:%s) to game server connection %s:%s"), 
			   *Function->GetName(), 
			   *Actor->GetName(), 
			   *GetNameSafe(Actor->GetOwner()),
			   *GetNameSafe(SubObject),
			   *Connection->GetDriver()->GetName(),
			   *Connection->GetName());

		Super::InternalProcessRemoteFunction(Actor, SubObject, Connection, Function, Parms, OutParms, Stack, bIsServer);
	}
	else
	{
		UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Ignoring %s on %s (sub-object:%s) to game server connection %s."), 
			   *Function->GetName(), 
			   *Actor->GetName(), 
			   *GetNameSafe(SubObject),
			   *Connection->GetName());
	}
}

bool UProxyBackendNetDriver::ShouldClientDestroyActor(AActor* Actor, EChannelCloseReason CloseReason) const
{
	// If an actor is destroyed remotely on a game server because it's being migrated to another server then it shouldn't be
	// destroyed on the proxy when removed from the replication system of the originating server. When the actor arrives on
	// the destination server it will be added to that server's replication system and the actor will be re-used on the proxy
	// since it's still referenced in the shared backend NetGUID cache.
	return (CloseReason != EChannelCloseReason::Migrated);
}

void UProxyNetDriver::RegisterGameServer(const FURL& GameServerURL)
{
	UE_LOG(LogNetProxy, Log, TEXT("Registering Game Server for URL: %s"), *GameServerURL.ToString());
	GameServerConnections.Emplace(GameServerURL);
}

bool UProxyNetDriver::IsConnectedToAllGameServers() const
{
	for (const FGameServerConnectionState& GameServerConnectionState : GameServerConnections)
	{
		if (GameServerConnectionState.NetDriver == nullptr ||
			GameServerConnectionState.NetDriver->ServerConnection == nullptr ||
			GameServerConnectionState.NetDriver->ServerConnection->GetConnectionState() != EConnectionState::USOCK_Open)
		{
			return false;
		}
	}

	return true;
}

int32 UProxyNetDriver::GetGameServerConnectionCount() const
{
	return GameServerConnections.Num();
}

FGameServerConnectionState* UProxyNetDriver::GetGameServerConnection(int32 Index)
{
	if (ensure(Index < GameServerConnections.Num()))
	{
		return &GameServerConnections[Index];
	}

	return nullptr;
}

bool UProxyNetDriver::InitBase(bool bInitAsClient, FNetworkNotify* InNotify, const FURL& URL, bool bReuseAddressAndPort, FString& Error)
{
	check(!bInitAsClient);

	UE_LOG(LogNetProxy, Log, TEXT("Initializing ProxyNetDriver with URL %s"), *URL.ToString());

	ProxyListenerNotify = NewObject<UProxyListenerNotify>(GEngine, UProxyListenerNotify::StaticClass());
	ProxyListenerNotify->SetProxyNetDriver(this);

	const bool bSuccess = Super::InitBase(bInitAsClient, ProxyListenerNotify, URL, bReuseAddressAndPort, Error);

	FString GameServerAddresses;
	if (FParse::Value(FCommandLine::Get(), TEXT("-ProxyGameServers="), GameServerAddresses, false))
	{
		TArray<FString> Addresses;
		GameServerAddresses.ParseIntoArray(Addresses, TEXT(","), true);

		for (const FString& Address : Addresses)
		{
			FURL GameServerURL { nullptr, *Address, ETravelType::TRAVEL_Absolute };
			if (ensureMsgf(GameServerURL.Valid, TEXT("Attempting to register an invalid ProxyGameServer URL. Input: %s. Parsed URL: %s"), *Address, *GameServerURL.ToString()))
			{
				RegisterGameServer(GameServerURL);
			}
		}
	}

	FString ClientPrimaryGameServer;
	if (FParse::Value(FCommandLine::Get(), TEXT("ProxyClientPrimaryGameServer="), ClientPrimaryGameServer))
	{
		PrimaryGameServerForNextClient = FCString::Atoi(ToCStr(ClientPrimaryGameServer));
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("ProxyCyclePrimaryGameServer")))
	{
		bCyclePrimaryGameServer = true;
	}

	SetReplicateTransactionally(false);
	
	DisableActorLogicAndGameCode();

	GuidCache = TSharedPtr<FNetGUIDCache>(new FProxyNetGUIDCache(this));

	// All of the instances of UProxyBackendNetDriver will use this shared GUID cache to ensure that objects
	// with the same NetGUID use the same object pointers and don't create duplicate objects for the same NetGUID.
	SharedBackendNetGuidCache = TSharedPtr<FNetGUIDCache>(new FProxyBackendNetGUIDCache(this));

	return bSuccess;
}

bool UProxyNetDriver::InitConnect(class FNetworkNotify* InNotify, const FURL& ConnectURL, FString& Error)
{
	checkf(0, TEXT("UProxyNetDriver is only intended to be used to receive connections and not establish outgoing connections."));
	return false;
}

void UProxyNetDriver::ForwardRemoteFunction(UObject* RootObject, UObject* SubObject, UFunction* Function, void* Parms)
{
	// This function is called when the proxy receives an RPC from a game client and will forward the function on
	// to the owning player's primary game server.

	// If the owner is a PlayerController it will be for a proxy connection. There is no need to map it to the PlayerController
	// on the game server because UNetDriver::ProcessRemoteFunction() will automatically send the RPC to the server connection
	// and ignores the value of AActor::GetNetConnection().
	AActor* OwningActor = Cast<AActor>(RootObject);
	if (!ensure(OwningActor != nullptr))
	{
		UE_LOG(LogNetProxy, Warning, TEXT("RPC: Ignoring %s on %s from proxy connection because it doesn't have an owner."), *Function->GetName(), *RootObject->GetName());
		return;
	}

	ULocalPlayer* OwningPlayer = Cast<ULocalPlayer>(OwningActor->GetNetOwningPlayerAnyRole());
	if (OwningPlayer == nullptr)
	{
		UE_LOG(LogNetProxy, Warning, TEXT("RPC: Ignoring %s on %s from proxy connection because it owner %s doesn't have an owning player"), *Function->GetName(), *RootObject->GetName(), *OwningActor->GetName());
		return;
	}

	UE_LOG(LogNetProxy, VeryVerbose, TEXT("RPC: Pre-forwarding %s on %s from proxy connection to game server."), *Function->GetName(), *OwningActor->GetName());

	if (TObjectPtr<APlayerController>* GamePlayerControllerPtr = ProxyPlayerToPrimaryGameServerPlayerController.Find(OwningPlayer))
	{
		UNetConnection* GameConnection = GamePlayerControllerPtr->Get()->NetConnection;
		if (GameConnection)
		{
			const bool bIsConnectionToGameServer = GameConnection->IsA(UProxyBackendNetConnection::StaticClass()) || GameConnection->IsA(UProxyBackendChildNetConnection::StaticClass());
			if (ensure(bIsConnectionToGameServer))
			{
				GameConnection->Driver->ProcessRemoteFunction(OwningActor, Function, Parms, static_cast<FOutParmRec*>(nullptr), static_cast<FFrame*>(nullptr), SubObject);
			}
			else
			{
				UE_LOG(LogNetProxy, Error, TEXT("RPC: Unable to forward %s on %s received from a proxy connection because it's going to be routed back to the proxy connection"), *Function->GetName(), *RootObject->GetName());
			}
		}
	}
	else
	{
		UE_LOG(LogNetProxy, Warning, TEXT("RPC: Unable to forward %s on %s because player %s isn't mapped to a primary game server."), *Function->GetName(), *RootObject->GetName(), *OwningPlayer->GetName());
	}
}

bool UProxyNetDriver::ShouldReplicateFunction(AActor* Actor, UFunction* Function) const
{
	// If any game code in the proxy world attempts to send an RPC it should not be called.
	return false;
}

void UProxyNetDriver::NotifyActorChannelOpen(UActorChannel* Channel, AActor* Actor)
{
	Super::NotifyActorChannelOpen(Channel, Actor);

	// The actor roles in the proxy must be replicated to the client as-is (i.e. the role on the client
	// must be the same as the role in the proxy). Since the client will always swap roles when receiving
	// replicated objects and the proxy is transparent to the client, the role is swapped on the proxy 
	// before replicating.
	SetRoleSwapOnReplicate(Actor, true);
}

void UProxyNetDriver::AddNetworkActor(AActor* Actor)
{
	// Ideally the proxy shouldn't spawn any actors since it's just used as a cache to pass state
	// between game clients and game servers. For now though, actors that have the role ROLE_Authority
	// will have replication disabled and the role set to ROLE_None. This stops them replicating to
	// clients and disable any game actor code that only performs when the role is ROLE_Authority.
	//
	// It's important to note this function is called for all actors spawned on the client, both ones
	// loaded by the proxy and those replicated from the connected game servers. It's assumed that 
	// the actors replicated from the game servers will not have a role of ROLE_Authority and will
	// therefore be unaffacted by this code and replicate as normal.
	if (Actor->GetIsReplicated())
	{
		if (Actor->GetLocalRole() == ROLE_Authority)
		{
			Actor->SetReplicates(false);
			Actor->SetRole(ROLE_None);
		}
	}

	Super::AddNetworkActor(Actor);
}

void UProxyNetDriver::RemoveNetworkActor(AActor* Actor)
{
	Super::RemoveNetworkActor(Actor);

	// Remove this actor from the proxy netguid cache. On a normal dedicated server there's a one-to-one
	// mapping between a NetGUID and the corresponding object - i.e. each unique object has a unique 
	// netguid. On the proxy an object can be created/destroyed repeatedly as it's migrated between
	// servers but will still maintain the same netguid (derived from a remote id). For this reason,
	// it's important to remove an object from the proxy netguid cache when it's being removed from
	// the replication system to avoid any conflicts in the cache which trigger checks/ensures.
	GuidCache->RemoveNetGUID(Actor);
}

bool UProxyNetDriver::ShouldCallRemoteFunction(UObject* Object, UFunction* Function, const FReplicationFlags& RepFlags) const
{
	return !RepFlags.bIgnoreRPCs;
}

void UProxyNetDriver::InternalProcessRemoteFunction(
	class AActor* Actor,
	class UObject* SubObject,
	class UNetConnection* Connection,
	class UFunction* Function,
	void* Parms,
	FOutParmRec* OutParms,
	FFrame* Stack,
	bool bIsServer)
{
	if (ULocalPlayer* Player = Cast<ULocalPlayer>(Actor->GetNetOwningPlayerAnyRole()))
	{
		// RPCs from game servers will be routed to proxy connections. Only RPCs from a connections primary game server will
		// be routed to the game client; other RPCs will be ignored.
		if (UNetConnection* ProxyConnection = GetProxyConnectionFromPrimaryPlayer(Player))
		{
			UPlayer* Owner = Actor->GetNetOwningPlayerAnyRole();
			UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Forwarding %s on %s (owner:%s) to proxy connection %s:%s for player %s"), *Function->GetName(), *Actor->GetName(), *GetNameSafe(Owner), *ProxyConnection->Driver->GetName(), *ProxyConnection->GetName(), *Player->GetName());
			Super::InternalProcessRemoteFunction(Actor, SubObject, ProxyConnection, Function, Parms, OutParms, Stack, bIsServer);
		}
		else
		{
			UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Ignoring %s on %s because player %s isn't a primary player."), *Function->GetName(), *Actor->GetName(), *Player->GetName());
		}
	}
	else
	{
		UE_LOG(LogNetProxy, Verbose, TEXT("RPC: Ignoring %s on %s because there is no actor owning player."), *Function->GetName(), *Actor->GetName());
	}
}

int32 UProxyNetDriver::ServerReplicateActors(float DeltaSeconds)
{
	// The owners are actors in the world are going to be game server player controlers. Since these controllers 
	// aren't replicated ot the client, and the client has it's own proxy player controller, we need to map an
	// acor's game server player controller owner to the corresponding proxy player controller during replication.
	TMap<AActor*, AActor*> OriginalActorOwners;
	for (const TSharedPtr<FNetworkObjectInfo>& ObjectInfo : GetNetworkObjectList().GetAllObjects())
	{
		AActor* Owner = ObjectInfo->Actor->Owner;
		if (APlayerController* GameServerController = Cast<APlayerController>(Owner))
		{
			OriginalActorOwners.Add(ObjectInfo->Actor, GameServerController);

			APlayerController* ProxyController = GetProxyControllerFromPrimaryGameServerController(GameServerController);
			AActor* Actor = const_cast<TSharedPtr<FNetworkObjectInfo>*>(&ObjectInfo)->Get()->Actor;
			Actor->Owner = ProxyController;
		}
	}

	int32 ActorCount = Super::ServerReplicateActors(DeltaSeconds);

	// Restore actor owners to game server player controllers.
	for (TPair<AActor*, AActor*>& Pair : OriginalActorOwners)
	{
		AActor* OriginalActor = Pair.Key;
		AActor* OriginalOwner = Pair.Value;
		if (const TSharedPtr<FNetworkObjectInfo>* ObjectInfo = GetNetworkObjectList().GetAllObjects().Find(OriginalActor))
		{
			AActor* Actor = const_cast<TSharedPtr<FNetworkObjectInfo>*>(ObjectInfo)->Get()->Actor;
			Actor->Owner = OriginalOwner;
		}
	}

	return ActorCount;
}

bool UProxyNetDriver::CanDowngradeActorRole(UNetConnection* ProxyConnection, AActor* Actor) const
{
	if (ULocalPlayer* Player = Cast<ULocalPlayer>(Actor->GetNetOwningPlayerAnyRole()))
	{
		// If this autonomous actor is owned by a player that is bound to the same proxy connection
		// as the attached proxy player controller, don't downgrade from ROLE_AutonomousProxy to ROLE_SimulatedProxy.
		if (Actor->GetRemoteRole() == ROLE_AutonomousProxy)
		{
			if (const UNetConnection* PlayerProxyConnection = const_cast<UProxyNetDriver*>(this)->GetProxyConnectionFromPrimaryPlayer(Player))
			{
				if (PlayerProxyConnection == ProxyConnection)
				{
					return false;
				}
			}

			return true;
		}
	}

	return false;
}

void UProxyNetDriver::Shutdown()
{
	for (FGameServerConnectionState& ConnectionState : GameServerConnections)
	{
		GEngine->DestroyNamedNetDriver(ConnectionState.World, ConnectionState.NetDriverName);
		ConnectionState.GameServerNotify->NetDriver = nullptr;
	}

	GameServerConnections.Reset();

	Super::Shutdown();
}

int32 UProxyNetDriver::GetNextGameServerClientId()
{
	return NextGameServerClientId++;
}

uint32 UProxyNetDriver::GetNextClientHandshakeId()
{
	return NextClientHandshakeId++;
}

void UProxyNetDriver::DisableActorLogicAndGameCode()
{
	// The proxy should only be replicating the exact state from the servers and passing it on
	// to clients and not tick actors or call any user actor callbacks.

	EnableExecuteRPCFunctions(false);
	EnablePreReplication(false);

#if UE_SUPPORT_FOR_ACTOR_TICK_DISABLE
	GetWorld()->EnableActorTickAndUserCallbacks(false);
#endif
}

void UProxyNetDriver::GameServerAssignPlayerController(UNetConnection* ChildGameServerConnection, UNetConnection* NotUsedParentGameServerConnection, APlayerController* GameServerPlayerController)
{
	UE_LOG(LogNetProxy, Log, TEXT("Received a new player controller %s:%s for connection %s:%s (client_handshake_id=%u)."), 
		   *GameServerPlayerController->GetName(), *GameServerPlayerController->GetClass()->GetName(),
		   *ChildGameServerConnection->GetDriver()->GetName(), *ChildGameServerConnection->GetName(),
		   GameServerPlayerController->GetClientHandshakeId());
	
	// The game server player controller is used as a client connection to the game server so must be ROLE_AutonomousProxy.
	GameServerPlayerController->SetRole(ROLE_AutonomousProxy);

	const uint32 ClientHandshakeId = GameServerPlayerController->GetClientHandshakeId();
	FMultiServerProxyInternalConnectionRoute* RoutePtr = ClientHandshakeIdToInternalRoute.Find(ClientHandshakeId);
	if (RoutePtr == nullptr)
	{
		UE_LOG(LogNetProxy, Error, TEXT("Failed to find a mapping for game server connection request (client_handshake_id=%u)"), ClientHandshakeId);
		return;
	}

	// Cache this value locally incase ClientHandshakeIdToInternalRoute changes and invalidates the pointer.
	FMultiServerProxyInternalConnectionRoute Route = *RoutePtr;
	
	UE_LOG(LogNetProxy, Log, TEXT("Found internal route (client_handshake_id=%u player=%s proxy_connection=%s:%s parent_game_server_connection=%s:%s)"), 
		   ClientHandshakeId,
		   *GetNameSafe(Route.Player),
			Route.ProxyConnection ? *GetNameSafe(Route.ProxyConnection->GetDriver()) : TEXT("None"),
		   *GetNameSafe(Route.ProxyConnection),
			Route.ParentGameServerConnection ? *GetNameSafe(Route.ParentGameServerConnection->GetDriver()) : TEXT("None"),
		   *GetNameSafe(Route.ParentGameServerConnection));

	ULocalPlayer* Player = Route.Player;
		
	// The player should only reference a proxy player controller if this game server connection
	// is the primary game server for the proxy connection (decided later in this function).
	Player->PlayerController = nullptr;
	
	// Since an existing player controller can be re-assigned it must be detached from any existing connections and players.
	if (GameServerPlayerController->NetConnection != nullptr)
	{
		UE_LOG(LogNetProxy, Log, TEXT("Player controller %s already assigned to connection %s:%s."),
			   *GameServerPlayerController->GetName(),
			   *GetNameSafe(GameServerPlayerController->NetConnection->Driver),
			   *GameServerPlayerController->NetConnection->GetName());

		DetachPlayerController(GameServerPlayerController);
	}

	// If a new player controller is spawned on the proxy from a game server it's assumed it will replace any
	// existing game server player controllers used by connections and players on the proxy. For this reason
	// always detach an existing game server player controllers from the connection.
	DetachPlayerController(ChildGameServerConnection->PlayerController);
	AttachPlayerController(GameServerPlayerController, ChildGameServerConnection, Player);

	// Find the proxy connection that established this connection to the game server.
	TObjectPtr<UNetConnection> ProxyConnection = Route.ProxyConnection;

	if (ensure(ProxyConnectionState.Contains(ProxyConnection)))
	{
		EProxyConnectionState State = ProxyConnectionState[ProxyConnection];

		UE_LOG(LogNetProxy, Log, TEXT("Attempting to assign game server player controller %s to proxy connection %s:%s (state=%s)"),
			*GetNameSafe(GameServerPlayerController),
			ProxyConnection ? *GetNameSafe(ProxyConnection->GetDriver()) : TEXT("None"),
			*GetNameSafe(ProxyConnection),
			*LexToString(State));

		switch (State)
		{
			case EProxyConnectionState::Disconnected:
				break;

			case EProxyConnectionState::ConnectingPrimary:
				{
					if (int32* PlayerPrimaryGameServerIdxPtr = ProxyPlayerToPrimaryGameServer.Find(Player))
					{
						int32 PlayerPrimaryGameServerIdx = *PlayerPrimaryGameServerIdxPtr;

						ensure(ProxyConnection->PlayerController == nullptr);

						if (ensure(PlayerPrimaryGameServerIdx < GameServerConnections.Num()))
						{
							FGameServerConnectionState& PlayerPrimaryGameServer = GameServerConnections[PlayerPrimaryGameServerIdx];
							if (PlayerPrimaryGameServer.NetDriver->ServerConnection == Route.ParentGameServerConnection)
							{
								UPlayer* PreviousPlayer = GameServerPlayerController->Player;
			
								APlayerController* ProxyPlayerController = GameServerPlayerController;
								{
									DetachPlayerController(ProxyConnection->PlayerController);

									ProxyConnection->SetConnectionState(EConnectionState::USOCK_Open);
									ProxyConnection->SetClientHandshakeId(ProxyPlayerController->GetClientHandshakeId());
									ProxyConnection->PlayerController = ProxyPlayerController;
									ProxyConnection->OwningActor = ProxyPlayerController;

									// The player always points to the proxy player controller if that player is
									// considered the primary player for the proxy connection.
									Player->PlayerController = ProxyPlayerController;

									ProxyPlayerToPrimaryGameServerPlayerController.Add(Player, GameServerPlayerController);

									UE_LOG(LogNetProxy, Log, TEXT("Successfully connected proxy connection %s:%s to primary game server connection %s:%s (game_server_controller=%s:%s proxy_controller=%s:%s player=%s client_handshake_id=%u)"),
										*ProxyConnection->GetDriver()->GetName(),
										*ProxyConnection->GetName(),
										*ChildGameServerConnection->GetDriver()->GetName(),
										*ChildGameServerConnection->GetName(),
										*GameServerPlayerController->GetName(),
										*GameServerPlayerController->GetClass()->GetName(),
										*ProxyPlayerController->GetName(),
										*ProxyPlayerController->GetClass()->GetName(),
										*Player->GetName(),
										ClientHandshakeId);

									ProxyConnectionState[ProxyConnection] = EProxyConnectionState::ConnectedPrimary;
								}
							}
						}
					}
					else
					{
						UE_LOG(LogNetProxy, Log, TEXT("Game server player controller %s not from proxy connection %s:%s primary game server"),
							*GameServerPlayerController->GetName(),
							*ProxyConnection->GetDriver()->GetName(),
							*ProxyConnection->GetName());
					}
				}
				break;

			case EProxyConnectionState::ConnectedPrimary:
				{
					if (!GameServerPlayerController->IsA(ANoPawnPlayerController::StaticClass()))
					{
						TObjectPtr<ULocalPlayer>* ExistingPrimaryPlayerPtr = ProxyConnectionToPrimaryPlayer.Find(ProxyConnection);
						if (ExistingPrimaryPlayerPtr)
						{
							ULocalPlayer* ExistingPrimaryPlayer = *ExistingPrimaryPlayerPtr;

							if (ProxyPlayerToPrimaryGameServerPlayerController.Contains(ExistingPrimaryPlayer))
							{
								int32* PreviousPrimaryGameServerIdxPtr = ProxyPlayerToPrimaryGameServer.Find(ExistingPrimaryPlayer);
								if (ensure(PreviousPrimaryGameServerIdxPtr))
								{
									int32 PreviousPrimaryGameServerIdx = *PreviousPrimaryGameServerIdxPtr;

									if (Player->GetCachedUniqueNetId() == ExistingPrimaryPlayer->GetCachedUniqueNetId())
									{
										int32 NewPrimaryGameServerIdx = GetGameServerWithPlayer(Player);

										UE_LOG(LogNetProxy, Log, TEXT("Changing primary game server for proxy connection %s:%s from player %s to %s (prev_game_server_idx=%d new_game_server_idx=%d)."),
											*ProxyConnection->Driver->GetName(),
											*ProxyConnection->GetName(),
											*ExistingPrimaryPlayer->GetName(),
											*Player->GetName(),
											PreviousPrimaryGameServerIdx,
											NewPrimaryGameServerIdx);
					
										ProxyPlayerToPrimaryGameServerPlayerController.Remove(ExistingPrimaryPlayer);

										DeregisterPrimaryGameServer(ProxyConnection, ExistingPrimaryPlayer);
										RegisterPrimaryGameServer(ProxyConnection, Player, NewPrimaryGameServerIdx);
				
										ExistingPrimaryPlayer->PlayerController = nullptr;
										Player->PlayerController = ProxyConnection->PlayerController;
										ProxyConnection->PlayerController->Player = Player;

										ProxyPlayerToPrimaryGameServerPlayerController.Add(Player, GameServerPlayerController);
									}
								}
							}
						}
					}
				}
				break;

		}
	}
			
	// Update the internal connection mapping to use the new child game server connection (if it's different from the parent connection).
	ClientHandshakeIdToInternalRoute.Remove(ClientHandshakeId);
	ClientHandshakeIdToInternalRoute.Add(ClientHandshakeId, Route);

	// If this was a parent connection send any join requests for any pending multiplexed connections.
	if (ChildGameServerConnection == Route.ParentGameServerConnection)
	{
		FGameServerConnectionState* CurrGameServerConnectionState = nullptr;
		for (FGameServerConnectionState& GameServerConnectionState : GameServerConnections)
		{
			if (GameServerConnectionState.NetDriver->ServerConnection == Route.ParentGameServerConnection)
			{
				CurrGameServerConnectionState = &GameServerConnectionState;
				break;
			}
		}

		if (ensure(CurrGameServerConnectionState))
		{
			FlushSplitJoinRequests(CurrGameServerConnectionState);
		}
	}
}

TSharedPtr<FNetGUIDCache> UProxyNetDriver::GetSharedBackendNetGuidCache()
{
	return SharedBackendNetGuidCache;
}

void UProxyNetDriver::FlushSplitJoinRequests(FGameServerConnectionState* GameServerConnectionState)
{
	EConnectionState ParentConnectionState = GameServerConnectionState->NetDriver->ServerConnection->GetConnectionState();
	if (!(ParentConnectionState == EConnectionState::USOCK_Open))
	{
		UE_LOG(LogNetProxy, Error, TEXT("Flushing split join requests on %s without the parent connection being opened."), 
			   *GameServerConnectionState->NetDriver->GetName());

		return;
	}

	UE_LOG(LogNetProxy, Log, TEXT("Flushing %d split join connection requests for connection %s:%s."), 
		   GameServerConnectionState->PendingSplitJoinRequests.Num(), *GameServerConnectionState->NetDriver->GetName(), *GameServerConnectionState->NetDriver->ServerConnection->GetName());

	for (FGameServerSplitJoinRequest& Request : GameServerConnectionState->PendingSplitJoinRequests)
	{
		UE_LOG(LogNetProxy, Log, TEXT("Sending queued connection (multiplexed) request to game server: %s (player=%s flags=%d client_handshake_id=%u)"),
			   *GameServerConnectionState->NetDriver->GetName(),
			   *Request.Player->GetName(),
			   Request.Flags,
			   Request.ClientHandshakeId);

		TArray<FString> Options;
		Options.Add(FString::Printf(TEXT("HandshakeId=%u"), Request.ClientHandshakeId));
		Request.Player->SendSplitJoin(Options, GameServerConnectionState->NetDriver, Request.Flags);
	}

	GameServerConnectionState->PendingSplitJoinRequests.Reset();
}

int32 UProxyNetDriver::GetGameServerWithPlayer(ULocalPlayer* Player)
{
	for (int32 GameServerIdx = 0; GameServerIdx < GameServerConnections.Num(); GameServerIdx++)
	{
		if (GameServerConnections[GameServerIdx].Players.Find(Player) != INDEX_NONE)
		{
			return GameServerIdx;
		}
	}

	return -1;
}

void UProxyNetDriver::DeregisterPrimaryGameServer(UNetConnection* ProxyConnection, ULocalPlayer* PreviousPrimaryPlayer)
{
	if (ensure(ProxyConnection->PlayerController))
	{
		FUniqueNetIdRepl& PlayerId = ProxyConnection->PlayerId;

		UE_LOG(LogNetProxy, Log, TEXT("Clearing player %s primary game server (proxy_connection=%s:%s)"),
			*PreviousPrimaryPlayer->GetName(),
			*GetNameSafe(ProxyConnection->GetDriver()),
			*ProxyConnection->GetName());

		ensure(ProxyPlayerToPrimaryGameServer.Contains(PreviousPrimaryPlayer));
		
		ProxyPlayerToPrimaryGameServer.Remove(PreviousPrimaryPlayer);
		ProxyConnectionToPrimaryPlayer.Remove(ProxyConnection);
	}
}

void UProxyNetDriver::RegisterPrimaryGameServer(UNetConnection* ProxyConnection, class ULocalPlayer* PrimaryPlayer, int32 GameServerConnectionStateIndex)
{
	if (ensure(GameServerConnectionStateIndex < GameServerConnections.Num()))
	{
		FUniqueNetIdRepl& PlayerId = ProxyConnection->PlayerId;

		UE_LOG(LogNetProxy, Log, TEXT("Configuring primary game server %d for player (player=%s proxy_connection=%s:%s)"),
			GameServerConnectionStateIndex,
			*PrimaryPlayer->GetName(),
			*ProxyConnection->GetDriver()->GetName(),
			*ProxyConnection->GetName());

		ensure(!ProxyPlayerToPrimaryGameServer.Contains(PrimaryPlayer));

		ProxyPlayerToPrimaryGameServer.Add(PrimaryPlayer, GameServerConnectionStateIndex);
		ProxyConnectionToPrimaryPlayer.Add(ProxyConnection, PrimaryPlayer);
	}
}

void UProxyNetDriver::AttachPlayerController(APlayerController* PlayerController, UNetConnection* Connection, ULocalPlayer* Player)
{
	// The presumed relationships between connection, player controller and player:
	//	
	//	ProxyConnection <-> ProxyPlayerController -> LocalPlayer
	//	LocalPlayer <- GameServerPlayerController <-> Game Server Connection
	//
	// This function doesn't associate the player with a player controller since it differs between
	// proxy and game server player controllers.

	UE_LOG(LogNetProxy, Log, TEXT("Attaching controller %s:%s on connection %s and player %s."),
		   *PlayerController->GetName(),
		   *PlayerController->GetClass()->GetName(),
		   *Connection->GetName(),
		   *Player->GetName());

	Connection->SetConnectionState(EConnectionState::USOCK_Open);
	Connection->SetClientHandshakeId(PlayerController->GetClientHandshakeId());

	// It's assumed the connection is not associated with a player controller.	
	ensure(Connection->PlayerController == nullptr);
	ensure(Connection->OwningActor == nullptr);

	Connection->PlayerController = PlayerController;
	Connection->OwningActor = PlayerController;
	
	PlayerController->NetConnection = Connection;
	PlayerController->Player = Player;
	
	Connection->LastReceiveTime = GetElapsedTime();
}

void UProxyNetDriver::DetachPlayerController(APlayerController* PlayerController)
{
	if (PlayerController)
	{
		UPlayer* Player = PlayerController->Player;

		UNetConnection* Connection = PlayerController->NetConnection;
		if (PlayerController->NetConnection)
		{
			Connection->PlayerController = nullptr;
			Connection->OwningActor = nullptr;
		}

		PlayerController->NetConnection = nullptr;
		PlayerController->Player = nullptr;

		// Only detach the player controller from the player if it's the one referenced by the player.
		if (Player)
		{
			if (Player->PlayerController == PlayerController)
			{
				Player->PlayerController = nullptr;
			}
		}

		UE_LOG(LogNetProxy, Log, TEXT("Detaching old controller %s:%s on %s attached to player %s and connection %s."),
			   *PlayerController->GetName(),
			   *PlayerController->GetClass()->GetName(),
			   *GetName(),
			   *GetNameSafe(Player),
			   *GetNameSafe(Connection));
	}
}

UNetConnection* UProxyNetDriver::GetProxyConnectionFromPrimaryPlayer(UPlayer* Player)
{
	if (ULocalPlayer* LocalPlayer = Cast<ULocalPlayer>(Player))
	{
		if (TObjectPtr<UNetConnection>* ConnectionPtr = ProxyPlayerToProxyConnection.Find(LocalPlayer))
		{
			return ConnectionPtr->Get();
		}
	}

	return nullptr;
}

APlayerController* UProxyNetDriver::GetProxyControllerFromPrimaryGameServerController(APlayerController* GameServerController)
{
	if (ULocalPlayer* Player = Cast<ULocalPlayer>(GameServerController->Player))
	{
		// The player's controller will always point to the proxy player controller.
		return Player->PlayerController;
	}

	return nullptr;
}