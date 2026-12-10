// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "IMessageContext.h"
#include "IMessageRpcClient.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "Containers/Ticker.h"

class FMessageEndpoint;
class IMessageBus;
class IMessageRpcCall;

struct FMessageRpcProgress;
struct FMessageEndpointBuilder;


/**
 * Implements an RPC client.
 *
 * Calls may be made from any thread. Replies are handled on the thread the client was created on (the endpoint's
 * recipient thread), and retries and timeouts on the core ticker, so the call table is guarded by CallsLock.
 *
 * The last reference may also be released on any thread, but the destructor then blocks until a reply handler or
 * ticker callback already running on another thread returns. Do not release it while holding a lock that a call's
 * continuation or progress delegate may take: that handler would wait on the lock while the destructor waits on it.
 */
class FMessageRpcClient
	: public IMessageRpcClient
{
public:

	/** Default constructor. */
	FMessageRpcClient();
	FMessageRpcClient(const FString& InDebugName, const TSharedRef<IMessageBus, ESPMode::ThreadSafe>& InMessageBus);
	
	/** Virtual destructor. */
	virtual ~FMessageRpcClient();

public:

	//~ IMessageRpcClient interface

	virtual void Connect(const FMessageAddress& InServerAddress) override;
	virtual void Disconnect() override;
	virtual bool IsConnected() const override;

protected:
	explicit FMessageRpcClient(FMessageEndpointBuilder&& InEndpointBuilder);

	/**
	 * Find the active RPC call for a received message.
	 *
	 * @param Context The context of the received message.
	 * @return The matching call object, or nullptr if not found.
	 */
	TSharedPtr<IMessageRpcCall> FindCall(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/**
	 * Sends an RPC call to the server.
	 *
	 * @param Call The RPC call to make.
	 */
	void SendCall(const TSharedPtr<IMessageRpcCall>& Call);

	/**
	 * Sends an RPC call to the given server address. Must not be called with CallsLock held.
	 *
	 * @param Call The RPC call to make.
	 * @param InServerAddress Where to send it; nothing is sent if it is invalid.
	 */
	void SendCall(const TSharedPtr<IMessageRpcCall>& Call, const FMessageAddress& InServerAddress);

protected:

	//~ IMessageRpcClient interface

	virtual void AddCall(const TSharedRef<IMessageRpcCall>& Call) override;
	virtual void CancelCall(const FGuid& CallId) override;

private:

	/**
	 * Points the client at a new server address, or at none if it is invalid, and fails every call in flight. The calls'
	 * continuations run after the swap, so a call they make goes to the new address.
	 */
	void SetServerAddress(const FMessageAddress& InServerAddress);

	/** Callback for FMessageRpcProgress messages. */
	void HandleProgressMessage(const FMessageRpcProgress& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Callback for handling all message types. */
	void HandleRpcMessages(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Callback for the ticker. */
	bool HandleTicker(float DeltaTime);

private:

	/**
	 * Guards Calls and ServerAddress. Calls are completed, timed out and sent with it released, so that promise
	 * continuations and progress delegates can call back into the client.
	 */
	mutable FCriticalSection CallsLock;

	/** Active RPC calls. */
	TMap<FGuid, TSharedPtr<IMessageRpcCall>> Calls;

	/**
	 * Set by the destructor before it fails the calls in flight, whose continuations may call back in. AddCall then
	 * fails new calls at once instead of adding them to a table that is about to be destroyed. Guarded by CallsLock.
	 */
	bool bDestroying = false;

	/** Message endpoint. */
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> MessageEndpoint;

	/** The RPC server's address. */
	FMessageAddress ServerAddress;

	/** Handle to the registered ticker. */
	FTSTicker::FDelegateHandle TickerHandle;
};
