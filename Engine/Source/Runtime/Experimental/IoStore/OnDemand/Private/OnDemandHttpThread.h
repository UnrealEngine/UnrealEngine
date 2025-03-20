// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if UE_ENABLE_REQUEST_THREAD

#include "ChunkRequestShared.h" // Very hefty
#include "Delegates/Delegate.h"
#include "HAL/Event.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/Runnable.h"
#include "Templates/UniquePtr.h"

class FRunnableThread;

namespace UE::IoStore
{

class FMultiEndpointHttpClient;

class FOnDemandThread final
	: public FRunnable
{
public:

	FOnDemandThread();
	virtual ~FOnDemandThread();

	static FOnDemandThread& Get();

	void QueueRequest(FChunkRequest* Request);
	void ReprioritizeRequest(FChunkRequest* Request);

	DECLARE_MULTICAST_DELEGATE(FOnTickIdle);

	FOnTickIdle& OnTickIdle()
	{
		return OnTickIdleDelegate;
	}

private:

	virtual bool Init() override;
	virtual uint32 Run() override;
	virtual void Stop() override;
	virtual void Exit() override;

	void TickRequests();
	void DrainHttpRequests();

	bool TryCreateHttpClient();
	void UpdateThreadPriorityIfNeeded();

private:
	static FOnDemandThread* SingletonInstance;
	TUniquePtr<FRunnableThread> Thread;

	FEventRef TickThreadEvent;

	FOnTickIdle OnTickIdleDelegate;
	TUniquePtr<FMultiEndpointHttpClient> HttpClient;

	FChunkRequestQueue HttpRequests;

	EThreadPriority ThreadPriority = EThreadPriority::TPri_Normal;
	std::atomic_bool bStopRequested = false;
	std::atomic_bool bHttpEnabled = true;
};

} //namespace UE::IoStore

#endif // UE_ENABLE_REQUEST_THREAD
