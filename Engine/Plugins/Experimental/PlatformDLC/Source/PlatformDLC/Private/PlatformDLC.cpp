// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformDLC.h"
#include "PlatformDLCModule.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"


namespace UE::PlatformDLC::Private
{
	static bool bIgnoreUnmountRequests = false;
	static FAutoConsoleVariableRef CVarIgnoreUnmountRequests(
		TEXT("PlatformDLC.IgnoreUnmountRequests"),
		bIgnoreUnmountRequests,
		TEXT("If true, platform DLC refuses to unmount and stays mounted for the rest of the session.\n")
		TEXT("Escape hatch for games that cannot guarantee nothing still has files open in the DLC when it is released (e.g. deferred pak unmounts).\n")
		TEXT("Costs the platform's per-mount memory and counts against the platform's mounted DLC limits."),
		ECVF_Default);
}


bool FGenericPlatformDLC::ShouldIgnoreUnmountRequest( FName DLCName )
{
	if (UE::PlatformDLC::Private::bIgnoreUnmountRequests)
	{
		UE_LOGF(LogPlatformDLC, Log, "Ignoring unmount request for DLC %ls (PlatformDLC.IgnoreUnmountRequests=1)", *DLCName.ToString());
		return true;
	}
	return false;
}


bool FGenericPlatformDLC::InitializeAsync()
{
	bool bShouldStart = false;
	{
		FScopeLock Lock(&InitLock);
		if (InitState.load(std::memory_order_relaxed) == EInitState::NotStarted)
		{
			InitState.store(EInitState::InProgress, std::memory_order_relaxed);
			bShouldStart = true;
		}
	}

	if (bShouldStart)
	{
		if (IsInGameThread())
		{
			BeginInitializeInternal();
		}
		else
		{
			ExecuteOnGameThread(UE_SOURCE_LOCATION, [this]()
			{
				BeginInitializeInternal();
			});
		}
		return true;
	}
	return false;
}


void FGenericPlatformDLC::RegisterInitializationCallback(TFunction<void()> Callback)
{
	check(Callback);

	bool bAlreadyComplete;
	{
		FScopeLock Lock(&InitLock);
		bAlreadyComplete = (InitState.load(std::memory_order_relaxed) == EInitState::Complete);
		if (!bAlreadyComplete)
		{
			PendingInitCallbacks.Add(MoveTemp(Callback));
		}
	}

	if (bAlreadyComplete)
	{
		ExecuteOnGameThread(UE_SOURCE_LOCATION, MoveTemp(Callback));
	}
}


void FGenericPlatformDLC::EndInitializeInternal()
{
	TArray<TFunction<void()>> InitCallbacks;
	{
		FScopeLock Lock(&InitLock);
		check(InitState.load(std::memory_order_relaxed) == EInitState::InProgress);

		InitState.store(EInitState::Complete, std::memory_order_release);
		InitCallbacks = MoveTemp(PendingInitCallbacks);
	}

	for (TFunction<void()>& InitCallback : InitCallbacks)
	{
		ExecuteOnGameThread(UE_SOURCE_LOCATION, MoveTemp(InitCallback));
	}

	UE_LOGF(LogPlatformDLC, Log, "Initialization complete");
}


void FGenericPlatformDLC::Shutdown()
{
	FScopeLock Lock(&InitLock);
	InitState.store(EInitState::NotStarted, std::memory_order_relaxed);
	PendingInitCallbacks.Empty();
}


void FGenericPlatformDLC::PostNotification( FName DLCName, ENotification Notification, bool bSuccess )
{
	UE_LOGF(LogPlatformDLC, Log, "PostNotification %ls: %ls %ls", *DLCName.ToString(), *LexToString(Notification), *LexToString(bSuccess));
	ExecuteOnGameThread( UE_SOURCE_LOCATION, [this, DLCName, Notification, bSuccess]
	{
		NotificationDelegate.Broadcast(DLCName, Notification, bSuccess);
	});
}
