// Copyright Epic Games, Inc. All Rights Reserved.

#include "MultiServerProxy.h"
#include "UnrealEngine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Net/DataChannel.h"

DEFINE_LOG_CATEGORY_STATIC(LogNetProxy, Log, All);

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

	// The default implementation of UPendingNetGame will only send the join request to the server when the level
	// has loaded. Since the proxy is not currently dependent on loading levels we just send the join request 
	// when receiving the welcome message to shortcut this logic.
	if (MessageType == NMT_Welcome)
	{
		SendJoin();
	}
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

	auto ProcessConnectionJoin = [this, ProxyConnection](int32 GameServerConnectionStateIndex, FGameServerConnectionState* GameServerConnectionState, bool bIsPrimaryGameServer)
	{
		if (GameServerConnectionState->NetDriver == nullptr)
		{
			static int32 GameServerDriverIndex = 0;
			FString Name = FString::Printf(TEXT("ProxyToGameServer-%d"), GameServerDriverIndex++);
			GEngine->CreateNamedNetDriver(ProxyNetDriver->GetWorld(), *Name, "ProxyBackendNetDriver");

			GameServerConnectionState->NetDriver = GEngine->FindNamedNetDriver(ProxyNetDriver->GetWorld(), *Name);
			GameServerConnectionState->NetDriver->SetWorld(ProxyNetDriver->GetWorld());
			Cast<UProxyBackendNetDriver>(GameServerConnectionState->NetDriver)->SetProxyNetDriver(ProxyNetDriver);

			UE_LOG(LogNetProxy, Log, TEXT("Created a game server NetDriver (name=%s, port=%d)"), *GameServerConnectionState->NetDriver->GetName(), GameServerConnectionState->Port);
		}

		// Spawn a temporary, placeholder controller and add it to the world.
		FActorSpawnParameters SpawnInfo;
		SpawnInfo.ObjectFlags |= RF_Transient;
		SpawnInfo.bDeferConstruction = true;
		APlayerController* NewController = ProxyNetDriver->GetWorld()->SpawnActor<APlayerController>(APlayerController::StaticClass(), SpawnInfo);
		ProxyNetDriver->GetWorld()->AddController(NewController);
					
		// Add a player to use on the game server.
		const FPlatformUserId GameServerClientId = FPlatformUserId::CreateFromInternalId(ProxyNetDriver->GetNextGameServerClientId());
		ULocalPlayer* NewPlayer = NewObject<ULocalPlayer>(GEngine, ULocalPlayer::StaticClass());
		NewController->SetPlayer(NewPlayer);
		ProxyNetDriver->GetWorld()->GetGameInstance()->AddLocalPlayer(NewPlayer, GameServerClientId);

		// The new player will use the same unique identifier as the incoming proxy connection so that it will be propogated up to 
		// the game servers through UNetConnection::PlayerId. This way each game server's incoming connection will have a PlayerId 
		// that corresponds to a client connected to the proxy.
		NewPlayer->SetCachedUniqueNetId(ProxyConnection->PlayerId);

		UNetConnection* GameServerConnection = GameServerConnectionState->NetDriver->ServerConnection;
		const bool bIsFirstGameServerConnection = (GameServerConnection == nullptr);
		if (bIsFirstGameServerConnection)
		{
			const int32 GameServerPort = GameServerConnectionState->Port;
			FString URLStr = FString::Format(TEXT("127.0.0.1:{0}"), { GameServerPort });
			FURL URL(nullptr, *URLStr, TRAVEL_Absolute);

			URL.AddOption(TEXT("AutonomousAsSimulated"));

			if (!bIsPrimaryGameServer)
			{
				URL.AddOption(TEXT("SpectatorOnly=1"));
			}

			// Start the connection flow to the game server.
			GameServerConnectionState->GameServerNotify = NewObject<UGameServerNotify>();
			GameServerConnectionState->GameServerNotify->Initialize(URL);
			GameServerConnectionState->GameServerNotify->InitNetDriver(GameServerConnectionState->NetDriver);
			GameServerConnectionState->GameServerNotify->SetFirstPlayer(NewPlayer);
			GameServerConnection = GameServerConnectionState->NetDriver->ServerConnection;

			ProxyNetDriver->PrepareGameServerConnection(GameServerConnection);

			// UNetDriver::Notify will be reset in UPendingNetGame above so it's important that we override
			// it here again to point to the proxy.
			GameServerConnectionState->NetDriver->Notify = GameServerConnectionState->GameServerNotify;

			// Use this placeholder controller on the incoming connection to the proxy and the outgoing
			// connection to the game server.
			GameServerConnection->PlayerController = NewController;
			GameServerConnection->OwningActor = NewController;
					
			// Register a delegate callback when a new connection is successfully established with the game server
			// to bind the connection to the game server to the proxy connection using a common player controller.
			GameServerConnection->GetOnConnectionOpened().AddUObject(ProxyNetDriver, &UProxyNetDriver::ConnectionHandshakeComplete);

			UE_LOG(LogNetProxy, Log, TEXT("Connecting to game server: %s:%s -> %s (controller=%s player=%s"), 
				   *ProxyConnection->GetName(),
				   *ProxyConnection->GetDriver()->GetName(), 
				   *GameServerConnection->GetDriver()->GetName(),
				   *NewController->GetName(),
				   *NewPlayer->GetName());
		}
		else
		{
			FGameServerSplitJoinRequest Request;
			Request.Player = NewPlayer;
			Request.bIsPrimaryGameServer = bIsPrimaryGameServer;

			// ULocalPlayer::SendSplitJoin() can only be called when the parent connection has been successfully opened. If 
			// the parent connection is not open yet, this player will be queued up and processed when the parent connection
			// has been opened (see UMultiProxyServer::ConnectionHandshakeComplete()).
			if (GameServerConnectionState->NetDriver->ServerConnection->GetConnectionState() == USOCK_Open)
			{
				GameServerConnectionState->PendingSplitJoinRequests.Add(Request);
				ProxyNetDriver->FlushSplitJoinRequests(GameServerConnectionState);

				UE_LOG(LogNetProxy, Log, TEXT("Connecting (multiplexed) to game server: %s:%s -> %s (controller=%s player=%s"), 
					   *ProxyConnection->GetName(),
					   *ProxyConnection->GetDriver()->GetName(), 
					   *GameServerConnection->GetDriver()->GetName(),
					   *NewController->GetName(),
					   *NewPlayer->GetName());
			}
			else
			{
				GameServerConnectionState->PendingSplitJoinRequests.Add(Request);
	
				UE_LOG(LogNetProxy, Log, TEXT("Queuing up connection (multiplexed) to game server: %s:%s -> %s (controller=%s player=%s"), 
					   *ProxyConnection->GetName(),
					   *ProxyConnection->GetDriver()->GetName(), 
					   *GameServerConnection->GetDriver()->GetName(),
					   *NewController->GetName(),
					   *NewPlayer->GetName());
			}
		}

		const int32 NewPlayerIndex = GameServerConnectionState->Players.Num();
		GameServerConnectionState->Players.Add(NewPlayer);
		
		FGameServerAndPlayerIndex Key; 
		Key.GameServerConnection = GameServerConnection;
		Key.PlayerIndex = NewPlayerIndex;
		ProxyNetDriver->GameToProxyConnection.Add(Key, ProxyConnection);

		if (bIsPrimaryGameServer)
		{
			ensure(ProxyNetDriver->ProxyConnectionToPrimaryPlayer.Find(ProxyConnection) == nullptr);

			ProxyConnection->PlayerController = NewController;
			ProxyConnection->OwningActor = NewController;

			UE_LOG(LogNetProxy, Log, TEXT("Configuring primary game server %s for player (player=%s:%d proxy_connection=%s:%s)"),
				   *GameServerConnection->GetDriver()->GetName(),
				   *NewPlayer->GetName(),
				   NewPlayerIndex,
				   *ProxyConnection->GetDriver()->GetName(),
				   *ProxyConnection->GetName());

			ProxyNetDriver->ProxyPlayerToPrimaryGameServer.Add(NewPlayer, GameServerConnectionStateIndex);
			ProxyNetDriver->ProxyConnectionToPrimaryPlayer.Add(ProxyConnection, NewPlayer);
		}
	};

	if (MessageType == NMT_Join)
	{
		// For now, the primary game server is always the first registered game server.
		const int32_t PrimaryGameServerIndex = 0;

		for (int32 Index = 0; Index < ProxyNetDriver->GetGameServerConnectionCount(); Index++)
		{
			const bool bIsPrimaryGameServer = Index == PrimaryGameServerIndex;
			ProcessConnectionJoin(PrimaryGameServerIndex, ProxyNetDriver->GetGameServerConnection(Index), bIsPrimaryGameServer);
		}
	}
	else
	{
		// Forward all other connection messages onto the existing handshake logic.
		ProxyNetDriver->GetWorld()->NotifyControlMessage(ProxyConnection, MessageType, Bunch);
	}
}

void UProxyBackendNetDriver::SetProxyNetDriver(TObjectPtr<UProxyNetDriver> InProxyNetDriver)
{
	ProxyNetDriver = InProxyNetDriver;
}

bool UProxyBackendNetDriver::InitBase(bool bInitAsClient, FNetworkNotify* InNotify, const FURL& URL, bool bReuseAddressAndPort, FString& Error)
{
	bool bSuccess = Super::InitBase(bInitAsClient, InNotify, URL, bReuseAddressAndPort, Error);

	if (bSuccess)
	{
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
		return;
	}

	ULocalPlayer* OwningPlayer = Cast<ULocalPlayer>(OwningActor->GetNetOwningPlayerAnyRole());
	if (OwningPlayer == nullptr)
	{
		return;
	}

	int32* GameServerConnectionIndex = ProxyNetDriver->ProxyPlayerToPrimaryGameServer.Find(OwningPlayer);
	if (GameServerConnectionIndex && *GameServerConnectionIndex < ProxyNetDriver->GameServerConnections.Num())
	{
		ProxyNetDriver->ProcessRemoteFunction(OwningActor, Function, Parms, static_cast<FOutParmRec*>(nullptr), static_cast<FFrame*>(nullptr), SubObject);
	}
}

void UProxyNetDriver::RegisterGameServer(int32 Port)
{
	UE_LOG(LogNetProxy, Log, TEXT("Registering proxy game server on port %d"), Port);

	FGameServerConnectionState GameServerConnectionState;
	GameServerConnectionState.Port = Port;
	GameServerConnections.Add(GameServerConnectionState);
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

	bool bSuccess = Super::InitBase(bInitAsClient, ProxyListenerNotify, URL, bReuseAddressAndPort, Error);

	if (bSuccess)
	{
		// Don't allow any RPCs received from clients to be executed, only forwarded to the game server.
		EnableExecuteRPCFunctions(false);
	}

	FString GameServerAddresses;
	if (FParse::Value(FCommandLine::Get(), TEXT("-ProxyGameServers="), GameServerAddresses, false))
	{
		TArray<FString> Addresses;
		GameServerAddresses.ParseIntoArray(Addresses, TEXT(","), true);

		for (const FString& Address : Addresses)
		{
			FString IPAddressStr, PortStr;
			Address.Split(TEXT(":"), &IPAddressStr, &PortStr);

			int32 Port = FCString::Atoi(ToCStr(PortStr));
			RegisterGameServer(Port);
		}
	}

	SetReplicateTransactionally(false);
	
#if UE_SUPPORT_FOR_ACTOR_TICK_DISABLE
	// The proxy should only be replicating the exact state from the servers and passing it on
	// to clients and not tick actors or call any user actor callbacks.
	GetWorld()->EnableActorTickAndUserCallbacks(false);
#endif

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

	AActor* OwningActor = Cast<AActor>(RootObject);
	if (!ensure(OwningActor != nullptr))
	{
		return;
	}

	ULocalPlayer* OwningPlayer = Cast<ULocalPlayer>(OwningActor->GetNetOwningPlayerAnyRole());
	if (OwningPlayer == nullptr)
	{
		return;
	}

	int32* GameServerConnectionIndex = ProxyPlayerToPrimaryGameServer.Find(OwningPlayer);
	if (GameServerConnectionIndex && *GameServerConnectionIndex < GameServerConnections.Num())
	{
		FGameServerConnectionState& GameServerConnection = GameServerConnections[*GameServerConnectionIndex];
		GameServerConnection.NetDriver->ProcessRemoteFunction(OwningActor, Function, Parms, static_cast<FOutParmRec*>(nullptr), static_cast<FFrame*>(nullptr), SubObject);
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

int32 UProxyNetDriver::GetNextGameServerClientId()
{
	return NextGameServerClientId++;
}

ULocalPlayer* UProxyNetDriver::GetPlayer(UNetConnection* GameServerConnection, APlayerController* PlayerController)
{
	const int32 PlayerIndex = PlayerController->NetPlayerIndex;
	ULocalPlayer* FoundPlayer = nullptr;

	for (FGameServerConnectionState& GameServerConnectionState : GameServerConnections)
	{
		if (GameServerConnectionState.NetDriver == GameServerConnection->GetDriver())
		{
			if (ensure(PlayerIndex < GameServerConnectionState.Players.Num()))
			{
				FoundPlayer = GameServerConnectionState.Players[PlayerIndex];
			}
		}
	}

	return FoundPlayer;
}

void UProxyNetDriver::PrepareGameServerConnection(UNetConnection* GameServerConnection)
{
	// Register a callback to retrieve the correct local player for this connection based on the player controller.
	GameServerConnection->SetLocalPlayerFunction([this](
		UNetConnection* GameServerConnection,
		APlayerController* PlayerController)
	{
		return GetPlayer(GameServerConnection, PlayerController);
	});
}

void UProxyNetDriver::ConnectionHandshakeComplete(UNetConnection* ChildGameServerConnection,
												  APlayerController* PlayerController,
												  UNetConnection* ParentGameServerConnection)
{
	const int32 PlayerIndex = PlayerController->NetPlayerIndex;
	FGameServerAndPlayerIndex Key; 
	Key.GameServerConnection = ParentGameServerConnection;
	Key.PlayerIndex = PlayerIndex;

	TObjectPtr<UNetConnection>* ProxyConnectionPtr = GameToProxyConnection.Find(Key);
	if (ProxyConnectionPtr)
	{
		TObjectPtr<UNetConnection> ProxyConnection = *ProxyConnectionPtr;
		check(ProxyConnection->Driver == this);

		ULocalPlayer* LocalPlayer = GetPlayer(ParentGameServerConnection, PlayerController);
		if (ensure(LocalPlayer))
		{
			int32* PlayerPrimaryGameServerIdx = ProxyPlayerToPrimaryGameServer.Find(LocalPlayer);
			if (PlayerPrimaryGameServerIdx && *PlayerPrimaryGameServerIdx < GameServerConnections.Num())
			{
				FGameServerConnectionState& PlayerPrimaryGameServer = GameServerConnections[*PlayerPrimaryGameServerIdx];
				if (PlayerPrimaryGameServer.NetDriver->ServerConnection == ParentGameServerConnection)
				{
					UE_LOG(LogNetProxy, Log, TEXT("Binding proxy connection %s:%s to game server connection %s:%s (controller=%s player=%s:%d)"),
						   *ProxyConnection->GetDriver()->GetName(),
						   *ProxyConnection->GetName(),
						   *ChildGameServerConnection->GetDriver()->GetName(),
						   *ChildGameServerConnection->GetName(),
						   *PlayerController->GetName(),
						   *LocalPlayer->GetName(),
						   PlayerIndex);

					// Called here because this is the first time we have a pointer to the child connection.
					PrepareGameServerConnection(ChildGameServerConnection);

					// Ensure that the proxy connection always uses the local player associated with this game connection.
					ProxyConnection->SetLocalPlayerFunction([LocalPlayer](
						UNetConnection* GameServerConnection,
						APlayerController* PlayerController)
					{
						return LocalPlayer;
					});

					// Complete the proxy connection handshake using the player controller replicated from the game server.
					ProxyConnection->HandleClientPlayer(PlayerController, ProxyConnection);
				}
			}
			
			// Remap the proxy connection to the new child connection.
			FGameServerAndPlayerIndex NewKey; 
			NewKey.GameServerConnection = ChildGameServerConnection; 
			NewKey.PlayerIndex = PlayerIndex;
			GameToProxyConnection.Remove(Key);
			GameToProxyConnection.Add(NewKey, ProxyConnection);
		}
	}

	// If this was a parent connection send any join requests for any pending multiplexed connections.
	if (ChildGameServerConnection == ParentGameServerConnection)
	{
		FGameServerConnectionState* CurrGameServerConnectionState = nullptr;
		for (FGameServerConnectionState& GameServerConnectionState : GameServerConnections)
		{
			if (GameServerConnectionState.NetDriver->ServerConnection == ParentGameServerConnection)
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

void UProxyNetDriver::FlushSplitJoinRequests(FGameServerConnectionState* GameServerConnectionState)
{
	if (GameServerConnectionState->NetDriver->ServerConnection->GetConnectionState() != EConnectionState::USOCK_Open)
	{
		UE_LOG(LogNetProxy, Error, TEXT("Flushing split join requests on %s without the parent connection being opened."), 
			   *GameServerConnectionState->NetDriver->GetName());

		return;
	}

	for (FGameServerSplitJoinRequest& Request : GameServerConnectionState->PendingSplitJoinRequests)
	{
		TArray<FString> Options;

		if (!Request.bIsPrimaryGameServer)
		{
			Options.Add(TEXT("SpectatorOnly=1"));
		}

		Request.Player->SendSplitJoin(Options, GameServerConnectionState->NetDriver);

		UE_LOG(LogNetProxy, Log, TEXT("Sending queued connection (multiplexed) request to game server: %s (player=%s"),
			   *GameServerConnectionState->NetDriver->GetName(),
			   *Request.Player->GetName());
	}

	GameServerConnectionState->PendingSplitJoinRequests.Reset();
}