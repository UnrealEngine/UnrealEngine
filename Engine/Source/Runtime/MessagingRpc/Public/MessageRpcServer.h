// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "IMessageContext.h"
#include "IMessageRpcServer.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/TopLevelAssetPath.h"

#include <atomic>

class FMessageEndpoint;
class FMessagingRpcModule;
class IAsyncProgress;
class IAsyncTask;
class IMessageBus;
class IMessageRpcHandler;
class IMessageRpcReturn;
struct FMessageEndpointBuilder;
struct FMessageRpcCancel;


/**
 * Implements an RPC server.
 *
 * Threading: AddHandler/RegisterHandler, SetSendProgressUpdate and Ping may be called from any thread. Requests and
 * cancels are handled on the endpoint's recipient thread (the thread that created the server); replies and progress
 * are sent from the core ticker. The call table and handler map are guarded by CallsLock, which is never held while a
 * handler, delegate or send runs.
 * OnNoHandler/OnNoHandlerWithPathName return unguarded delegates that run on the recipient thread: bind them before
 * the server receives requests, or on that thread.
 *
 * The last reference may also be released on any thread, but the destructor then blocks until all messages has been
 * processed (HandleRequest or OnNoHandler). Do not release it while holding a lock that a call's continuation can take.
 */
class FMessageRpcServer
	: public IMessageRpcServer
{
public:
	/** Default constructor. */
	MESSAGINGRPC_API FMessageRpcServer();
	MESSAGINGRPC_API FMessageRpcServer(const FString& InDebugName, const TSharedRef<IMessageBus, ESPMode::ThreadSafe>& InMessageBus);

	/** Virtual destructor. */
	MESSAGINGRPC_API virtual ~FMessageRpcServer();

public:

	//~ IMessageRpcServer interface

	MESSAGINGRPC_API virtual void AddHandler(const FTopLevelAssetPath& RequestMessageType, const TSharedRef<IMessageRpcHandler>& Handler) override;
	MESSAGINGRPC_API virtual const FMessageAddress& GetAddress() const override;
MESSAGINGRPC_API PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual FOnMessageRpcNoHandler& OnNoHandler() override;
MESSAGINGRPC_API PRAGMA_ENABLE_DEPRECATION_WARNINGS
	virtual FOnMessagePathNameRpcNoHandler& OnNoHandlerWithPathName() override;
	MESSAGINGRPC_API virtual void SetSendProgressUpdate(bool InSendProgress) override;
	MESSAGINGRPC_API virtual void Ping(const FMessageAddress& Recipient) override;
protected:
	MESSAGINGRPC_API explicit FMessageRpcServer(FMessageEndpointBuilder&& InEndpointBuilder);

	struct FReturnInfo
	{
		FMessageAddress ClientAddress;
		FDateTime LastProgressSent;
		TSharedPtr<IAsyncProgress> Progress;
		TSharedPtr<IMessageRpcReturn> Return;
		TSharedPtr<IAsyncTask> Task;
	};

	MESSAGINGRPC_API TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> GetEndpoint() const;

	/** Processes an FMessageRpcCancel message. */
	MESSAGINGRPC_API void ProcessCancelation(const FMessageRpcCancel& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Processes an RPC request message. */
	MESSAGINGRPC_API void ProcessRequest(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Send a progress message to the RPC client that made the RPC call. */
	MESSAGINGRPC_API void SendProgress(const FGuid& CallId, const FReturnInfo& ReturnInfo);

	/** Send a result message to the RPC client that made the RPC call. */
	MESSAGINGRPC_API void SendResult(const FGuid& CallId, const FReturnInfo& ReturnInfo);

protected:

	/** Message endpoint. */
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> MessageEndpoint;

private:

	/** Handles all incoming messages. */
	void HandleMessage(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles the ticker. */
	bool HandleTicker(float DeltaTime);

private:

	/** Guards Handlers and Returns. */
	mutable FCriticalSection CallsLock;

	/** Registered request message handlers. */
	TMap<FTopLevelAssetPath, TSharedPtr<IMessageRpcHandler>> Handlers;

	/* Delegate that is executed when a received RPC message has no registered handler. */
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FOnMessageRpcNoHandler NoHandlerDelegate;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/* Delegate that is executed when a received RPC message has no registered handler. */
	FOnMessagePathNameRpcNoHandler NoHandlerDelegateWithPathName;

	/** Collection of pending RPC returns. */
	TMap<FGuid, FReturnInfo> Returns;

	/** Handle to the registered ticker. */
	FTSTicker::FDelegateHandle TickerHandle;

	/** If the server sends progress updates. */
	std::atomic<bool> bSendProgress = true;
};
