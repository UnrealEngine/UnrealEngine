// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Event.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeCounter.h"
#include "IPAddress.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"
#include "Containers/SpscQueue.h"
#include "Templates/Tuple.h"
#include "Tickable.h"

#define UE_API VERSEMESSAGESERVER_API

namespace VerseMessageServer
{
class FVerseMessageServer;

// A unique id assigned to a client when they first connect (not guaranteed to be in any particular integer order)
enum class EClientId : int32
{
	Default = 0,
	Max = 0x7FFFFFFE
};

DECLARE_EVENT_OneParam(FVerseMessageServer, FOnClient, const EClientId /*ClientId*/);

class IVerseMessageReceiver
{
public:
	/**
	 * Sets the message erver for this receiver;
	 */
	virtual void Configure(FVerseMessageServer* InMessageServer) = 0;

	/**
	 * Process a JSON message coming in from the client
	 * Returns the response message JSON
	 */
	virtual uLang::TOptional<uLang::CUTF8String> OnReceiveMessage(const uLang::CUTF8StringView& MessageJSON, const EClientId ClientId) = 0;
};

/**
 * Opens TCP/IP port and communicates with Client(s) via JSON-formatted, UTF8-encoded messages.
 * 
 * This class processes messages on the main game thread via being a FTickableGameObject to avoid
 * running into non-thread safe operations when receivers handle incoming messages.
 */
class FVerseMessageServer final : public FRunnable, public FTickableGameObject
{
public:
	UE_API FVerseMessageServer();
	UE_API ~FVerseMessageServer();

	//~ Begin FRunnable interface
	void Stop() override
	{
		StopRequested.Set(true);
		StopEvent->Trigger();
	}
	//~ End FRunnable interface

	//~ Begin FTickableGameObject interface
	UE_API void Tick(float DeltaTime) override;
	bool IsTickableWhenPaused() const override { return true; }
	bool IsTickableInEditor() const override { return true; }
	UE_API TStatId GetStatId() const override;
	//~ End FTickableGameObject interface

	//~ Begin IVerseMessageServer interface
	UE_API void Configure(IVerseMessageReceiver* InReceiver);
	UE_API bool SendMessageToClient(const uLang::CUTF8String& InMessage, const EClientId ClientId);
	int32 NumClients() const { return Connections.Num(); }
	//~ End IVerseMessageServer interface

	UE_API bool Initialize(const int32 PortNumber);
	IVerseMessageReceiver* GetReceiver() { return Receiver; }
	bool IsRunning() { return (Running.GetValue() != 0); };
	void DisconnectClient(const EClientId ClientId)
	{
		PendingDisconnects.Add(ClientId);
	}

	/**
	 * Delegates for hooking into connection events
	 */
	FOnClient& OnClientConnected()
	{
		return OnClientConnectedEvent;
	}
	FOnClient& OnClientDisconnected()
	{
		return OnClientDisconnectedEvent;
	}

protected:
	//~ Begin FRunnable interface
	bool Init() override
	{
		return true;
	}
	UE_API uint32 Run() override;
	UE_API void Exit() override;
	//~ End FRunnable interface

	UE_API void ProcessClient(const EClientId ClientId, FSocket* ClientSocket);
	UE_API void ProcessMessageFromClient(const EClientId ClientId, const uLang::CUTF8StringView& Message);
	UE_API void PurgeConnections();

	IVerseMessageReceiver* Receiver;

	// Holds the server (listening) socket
	FSocket* Socket;

	// Holds the server thread object
	FRunnableThread* Thread;

	// Holds the address that the server is bound to
	TSharedPtr<FInternetAddr> ListenAddr;

	// Holds the list of all client connections
	TMap<EClientId, FSocket*> Connections;

	// Holds the list of clients waiting to be disconnected
	TArray<EClientId> PendingDisconnects;

	// Holds a flag indicating whether the thread should stop executing
	FThreadSafeCounter StopRequested;

	// Wakes the listener thread from its idle wait as soon as a stop is requested
	FEventRef StopEvent{EEventMode::ManualReset};

	// Is the listener thread up and running
	FThreadSafeCounter Running;

	// Client Id counter
	uint32 ClientIdCounter;

	// Delegate callback events
	FOnClient OnClientConnectedEvent;
	FOnClient OnPostClientConnectedEvent; // this broadcasts immediatly after any OnClientConnectedEvent's have resolved
	FOnClient OnClientDisconnectedEvent;

	// Message Queue for queueing up messages from `ProcessClient` and dequeueing from `Tick`
	TSpscQueue<TTuple<EClientId, uLang::CUTF8String>> IncomingMessageQueue;
};
} // namespace VerseMessageServer

#undef UE_API
