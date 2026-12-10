// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/OnDemandDebugEvents.h"

#if UE_IAX_DEBUG_EVENTS_ENABLED

#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include <atomic>

namespace UE::IoStore
{

static FOnDemandDebugStreamingRequestDelegate& GetOnDemandDebugStreamingRequestDelegate()
{
	static FOnDemandDebugStreamingRequestDelegate Delegate;
	return Delegate;
}

/** Whether the delegate has listeners. Only says whether to broadcast, so relaxed ordering is enough. */
static std::atomic<bool> GHasOnDemandDebugStreamingRequestListeners{false};

/** Serializes adding and removing listeners, so the flag is always set from the delegate's latest state. */
static FCriticalSection& GetOnDemandDebugStreamingRequestListenersLock()
{
	static FCriticalSection Lock;
	return Lock;
}

// The flag is read back from the delegate rather than counted, so it cannot drift when a listener is unbound or a
// weak binding expires and is compacted away.
static void UpdateOnDemandDebugStreamingRequestListenersFlag()
{
	GHasOnDemandDebugStreamingRequestListeners.store(GetOnDemandDebugStreamingRequestDelegate().IsBound(), std::memory_order_relaxed);
}

FDelegateHandle AddOnDemandDebugStreamingRequestListener(FOnDemandDebugStreamingRequestDelegate::FDelegate&& Listener)
{
	FScopeLock Lock(&GetOnDemandDebugStreamingRequestListenersLock());
	const FDelegateHandle Handle = GetOnDemandDebugStreamingRequestDelegate().Add(MoveTemp(Listener));
	UpdateOnDemandDebugStreamingRequestListenersFlag();
	return Handle;
}

void RemoveOnDemandDebugStreamingRequestListener(FDelegateHandle Handle)
{
	FScopeLock Lock(&GetOnDemandDebugStreamingRequestListenersLock());
	// Remove waits for any broadcast under way, as Broadcast holds the delegate's lock while it calls listeners.
	GetOnDemandDebugStreamingRequestDelegate().Remove(Handle);
	UpdateOnDemandDebugStreamingRequestListenersFlag();
}

bool HasOnDemandDebugStreamingRequestListeners()
{
	return GHasOnDemandDebugStreamingRequestListeners.load(std::memory_order_relaxed);
}

void BroadcastOnDemandDebugStreamingRequest(const FOnDemandDebugStreamingRequestParams& Event)
{
	GetOnDemandDebugStreamingRequestDelegate().Broadcast(Event);
}

} // namespace UE::IoStore

#endif // UE_IAX_DEBUG_EVENTS_ENABLED
