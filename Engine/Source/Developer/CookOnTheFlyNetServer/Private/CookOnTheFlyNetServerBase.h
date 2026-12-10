// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CookOnTheFlyNetServer.h"
#include "HAL/Runnable.h"

class FCookOnTheFlyNetworkServerBase;

class FCookOnTheFlyClientConnectionBase
	: public UE::Cook::ICookOnTheFlyClientConnection
	, private FRunnable
{
public:
	FCookOnTheFlyClientConnectionBase(FCookOnTheFlyNetworkServerBase& InOwner);
	virtual ~FCookOnTheFlyClientConnectionBase();

	FName GetPlatformName() const override
	{
		return PlatformName;
	}

	const ITargetPlatform* GetTargetPlatform() const override
	{
		return TargetPlatform;
	}

	bool GetIsSingleThreaded() const override
	{
		return bIsSingleThreaded;
	}

	void SetZenInfo(const FString& InProjectId, const FString& InOplogId, const FString& InHostName, uint16 InHostPort) override
	{
		ZenProjectId = InProjectId;
		check(InOplogId == PlatformName);
		ZenHostName = InHostName;
		ZenHostPort = InHostPort;
	}

	bool Initialize();

	bool SendMessage(const UE::Cook::FCookOnTheFlyMessage& Message) override;

	bool IsRunning()
	{
		return bRunning;
	}

	void Disconnect()
	{
		Stop();
	}

protected:
	/**
	 * Stops the worker and waits for it. A subclass destructor must call this before destroying the socket or handle
	 * the worker reads and writes, because the base destructor runs after the subclass has already torn that down.
	 */
	void StopWorkerThread();

	/**
	 * Tells the owner this client is gone, once. A subclass destructor must call this after StopWorkerThread and before
	 * destroying its transport, so a listener that sends to the connection never races the transport teardown. The base
	 * destructor calls it again, which does nothing.
	 */
	void NotifyClientDisconnected();

	/** True once Stop has been called. Transports whose blocking wait cannot be interrupted from another thread poll this between slices. */
	bool IsStopRequested() const { return bStopRequested; }

private:
	virtual void OnInit() {}

	virtual bool Init() override
	{
		OnInit();
		return true;
	}

	virtual uint32 Run() override;

	virtual void Stop() override
	{
		bStopRequested = true;
		OnStop();
	}

	/**
	 * Called from Stop on another thread while the worker may be blocked in ReceivePayload. Transports must make that
	 * receive return, otherwise killing the thread on shutdown waits forever while a client stays connected.
	 */
	virtual void OnStop() {}

	virtual void OnExit() {}

	virtual void Exit() override
	{
		OnExit();
		bRunning = false;
	}

	bool ProcessPayload(FArchive& Payload);
	virtual bool ReceivePayload(FArrayReader& Payload) = 0;
	virtual bool SendPayload(const TArray<uint8>& Out) = 0;

	FCookOnTheFlyNetworkServerBase& Owner;
	FName PlatformName;
	ITargetPlatform* TargetPlatform = nullptr;
	bool bIsSingleThreaded = false;
	TAtomic<bool> bStopRequested{ false };
	TAtomic<bool> bRunning{ true };
	FRunnableThread* WorkerThread = nullptr;
	bool bClientConnectedBroadcasted = false;

	/** Set once the handshake response has been sent. Nothing else may be sent before it, the client reads the response first. */
	TAtomic<bool> bHandshakeComplete{ false };

	FString ZenProjectId;
	FString ZenHostName;
	uint16 ZenHostPort = 0;
};

class FCookOnTheFlyNetworkServerBase
	: public UE::Cook::ICookOnTheFlyNetworkServer
{
	friend class FCookOnTheFlyClientConnectionBase;

public:
	FCookOnTheFlyNetworkServerBase(const TArray<ITargetPlatform*>& InActiveTargetPlatforms);

	bool ProcessRequest(FCookOnTheFlyClientConnectionBase& Connection, const UE::Cook::FCookOnTheFlyRequest& Request);

	DECLARE_DERIVED_EVENT(FCookOnTheFlyNetworkServerBase, UE::Cook::ICookOnTheFlyNetworkServer::FClientConnectionEvent, FClientConnectionEvent);
	FClientConnectionEvent& OnClientConnected() override
	{
		return ClientConnectedEvent;
	}

	FClientConnectionEvent& OnClientDisconnected() override
	{
		return ClientDisconnectedEvent;
	}

	FHandleRequestDelegate& OnRequest(UE::Cook::ECookOnTheFlyMessage MessageType) override;

private:
	FClientConnectionEvent ClientConnectedEvent;
	FClientConnectionEvent ClientDisconnectedEvent;
	TMap<UE::Cook::ECookOnTheFlyMessage, FHandleRequestDelegate> Handlers;
	TArray<ITargetPlatform*> ActiveTargetPlatforms;
};
