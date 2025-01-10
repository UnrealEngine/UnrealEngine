// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/PendingNetGame.h"
#include "IpNetDriver.h"
#include "MultiServerProxy.generated.h"

USTRUCT()
struct FGameServerSplitJoinRequest
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<class ULocalPlayer> Player;

	bool bIsPrimaryGameServer;
};

/**
 * All of the state associated with a proxy server connection to a backend game server.
 */ 
USTRUCT()
struct FGameServerConnectionState
{
	GENERATED_BODY()

	int32 Port;

	UPROPERTY()
	TObjectPtr<class UNetDriver> NetDriver;

	UPROPERTY()
	TArray<TObjectPtr<class ULocalPlayer>> Players;

	UPROPERTY()
	TObjectPtr<UGameServerNotify> GameServerNotify;

	UPROPERTY()
	TArray<FGameServerSplitJoinRequest> PendingSplitJoinRequests;
};

USTRUCT()
struct FGameServerAndPlayerIndex
{
	GENERATED_BODY()

	bool operator==(const FGameServerAndPlayerIndex& Rhs) const
	{
		return GetTypeHash(Rhs) == GetTypeHash(*this);
	}

	friend uint32 GetTypeHash(const FGameServerAndPlayerIndex& Obj)
	{
		return HashCombine(::GetTypeHash(Obj.PlayerIndex), ::GetTypeHash(Obj.GameServerConnection));
	}

	UPROPERTY()
	TObjectPtr<UNetConnection> GameServerConnection;

	int32 PlayerIndex;
};

/** 
 * Intercept outgoing connection requests to game servers from the proxy server.
 *
 * Ensure that NMT_Join is sent after receiving NMT_Welcome from a game server. Normally
 * NMT_Join will be sent after a level is loaded but the proxy doesn't currently handle 
 * loading levels when connecting to a server. IMPORTANT: Once level loading functionality 
 * has been added, this class can be removed.
 *
 * Defaults to the behavior in UPendingNetGame which normally handles all outgoing 
 * connections to a game server.
 */
UCLASS()
class UGameServerNotify : public UPendingNetGame
{
public:

	GENERATED_BODY()

	virtual void 					NotifyAcceptedConnection(UNetConnection* Connection) override;
	virtual EAcceptConnection::Type NotifyAcceptingConnection() override;
	virtual bool 					NotifyAcceptingChannel(class UChannel* Channel) override;
	virtual void 					NotifyControlMessage(UNetConnection* GameServerConnection, uint8 MessageType, class FInBunch& Bunch) override;
	virtual class ULocalPlayer* 	GetFirstGamePlayer();

	/** Set the value to be returned by GetFirstGamePlayer(). */
	void SetFirstPlayer(TObjectPtr<class ULocalPlayer> Player);

private:
	UPROPERTY()
	TObjectPtr<class ULocalPlayer> FirstPlayer;
};

/** 
 * Intecept incoming from clients to the proxy server.
 *
 * Intercept NMT_Join when a client connects to the proxy, establishes a connection to
 * a game server and performs the logic required to associate these two connections and
 * forward state replicated from the game server to the client.
 * 
 * Defaults to the behavior in UWorld which normally handles all incoming game server 
 * connections.
 */
UCLASS()
class UProxyListenerNotify : public UObject, 
							 public FNetworkNotify
{
public:

	GENERATED_BODY()

	void SetProxyNetDriver(TObjectPtr<class UProxyNetDriver> InProxyNetDriver);

	virtual void 					NotifyAcceptedConnection(UNetConnection* Connection) override;
	virtual EAcceptConnection::Type NotifyAcceptingConnection() override;
	virtual bool 					NotifyAcceptingChannel(class UChannel* Channel) override;
	virtual void 					NotifyControlMessage(UNetConnection* ProxyConnection, uint8 MessageType, class FInBunch& Bunch) override;

private:

	UPROPERTY()
	TObjectPtr<class UProxyNetDriver> ProxyNetDriver;
};

/** 
 * A driver that is used by UProxyNetDriver to connect to backend game servers.
 */
UCLASS()
class MULTISERVERREPLICATION_API UProxyBackendNetDriver : public UIpNetDriver
{
	GENERATED_BODY()

public:

	void SetProxyNetDriver(TObjectPtr<UProxyNetDriver> InParentNetDriver);

	virtual bool InitBase(bool bInitAsClient, FNetworkNotify* InNotify, const FURL& URL, bool bReuseAddressAndPort, FString& Error);
	virtual void ForwardRemoteFunction(UObject* RootObject, UObject* SubObject, UFunction* Function, void* Parms) override;

private:

	UPROPERTY()
	TObjectPtr<UProxyNetDriver> ProxyNetDriver;
};

/**
* A network proxy that intercepts and forwards UE game network connections to game servers.
*
* This proxy externally behaves the same as a normal game server which means any game client
* can connect to it without any special configuration.
*
* Internally, the proxy is made up of a NetDriver that listens for incoming connections known
* as proxy connections, and a NetDriver for each connection to a backend game server. State from
* the backend servers is replicated into a single, shared UWorld and the listening NetDriver 
* replicates that state out to proxy connections.
*
* When a client connects to the proxy, the proxy establishes a connection to each backend game
* server. This means that the proxy will hold an instance of ULocalPlayer and APlayerController 
* for each client connected to the proxy multiplied by each game server (e.g. 2 clients and 2 
* game servers would result in 4 instances of APlayerController and ULocalPlayer).
* 
* The instances of APlayerController set their member variable APlayerController::NetConnection
* to a proxy connection. This means that calls to APlayerController::GetNetConnection() will 
* always be to a proxy connection that lead to the instantiation of that controller.
*
* A player connected to the proxy considers one of the backend servers to be it's primary 
* game server. This allows the proxy to preserve the idea that a player is logically connected
* to only one game server (e.g. a player controller can only possess a single pawn at a time).
*
* All actors replicated to the proxy from remote game servers will have the same role as a client
* (ROLE_SimulatedProxy or ROLE_AutonomousProxy) and will be replicated as-is to the proxy client.
*/
UCLASS()
class MULTISERVERREPLICATION_API UProxyNetDriver : public UIpNetDriver
{
	GENERATED_BODY()

public:
	
	/** Register a game server. */
	void RegisterGameServer(int32 Port);

	/** Return true if all registered servers are connected. */
	bool IsConnectedToAllGameServers() const;

	/** Enumerate through all outgoing connections to game servers. */
	int32 GetGameServerConnectionCount() const;
	FGameServerConnectionState* GetGameServerConnection(int32 Index);

	virtual bool InitBase(bool bInitAsClient, FNetworkNotify* InNotify, const FURL& URL, bool bReuseAddressAndPort, FString& Error) override;
	virtual bool InitConnect(class FNetworkNotify* InNotify, const FURL& ConnectURL, FString& Error) override;
	virtual void ForwardRemoteFunction(UObject* RootObject, UObject* SubObject, UFunction* Function, void* Parms) override;
	virtual bool ShouldReplicateFunction(AActor* Actor, UFunction* Function) const override;
	virtual void NotifyActorChannelOpen(UActorChannel* Channel, AActor* Actor) override;
	virtual void AddNetworkActor(AActor* Actor) override;

	/** Get the next identifier for incoming client connections to the proxy. */
	int32 GetNextProxyClientId();
	
	/** Get the next identifier for outgoing connections to game servers. */
	int32 GetNextGameServerClientId();

private:

	friend class UProxyListenerNotify;

	// Classes in EngineTest that test the behavior of UMultiServerProxy.
	friend class FNetTestProxyRPCRouting;
	friend class FNetTestProxyConnectionRouting;
	
	friend class UProxyBackendNetDriver;
	
	/** Return the local player associated with a connection to a game server. */
	class ULocalPlayer* GetPlayer(UNetConnection* GameServerConnection, APlayerController* PlayerController);

	/** Perform common configuration of a connection to a game server. */
	void PrepareGameServerConnection(UNetConnection* GameServerConnection);

	/** Called when a game server connection has been established. */
	void ConnectionHandshakeComplete(UNetConnection* ChildGameServerConnection,
									 APlayerController* PlayerController,
									 UNetConnection* ParentGameServerConnection);

	/** Send any split join requests that have been queued up to the game server. */
	void FlushSplitJoinRequests(FGameServerConnectionState* GameServerConnectionState);

	/** Map a game server and player controller index to a proxy connection. */
	UPROPERTY()
	TMap<FGameServerAndPlayerIndex, TObjectPtr<UNetConnection>> GameToProxyConnection;

	/** Map a proxy connection to a primary proxy player. */
	UPROPERTY()
	TMap<TObjectPtr<UNetConnection>, TObjectPtr<class ULocalPlayer>> ProxyConnectionToPrimaryPlayer;

	/** Map a proxy player to it's primary game server index. */
	UPROPERTY()
	TMap<TObjectPtr<class ULocalPlayer>, int32> ProxyPlayerToPrimaryGameServer;

	/** 
	 * Net drivers and associated state used to connect to backend game servers.
	 *
	 * NOTE: This will need to be replaced with a TMap or similar to handle disconnects to the game servers.
	 */
	UPROPERTY()
	TArray<FGameServerConnectionState> GameServerConnections;

	/** Proxy listener handshake logic. */
	UPROPERTY()
	TObjectPtr<UProxyListenerNotify> ProxyListenerNotify;

	int32 NextGameServerClientId = 0;
};
