// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Experimental/ZenServerInterface.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include <atomic>

#define UE_API STORAGESERVERWIDGETS_API

namespace UE::Zen
{

class FServiceInstanceManager
{
public:
	// NotReady cannot distinguish starting from draining; it uses a shorter retry cadence than Unknown.
	enum class EObservedState : uint8
	{
		Unknown,
		Stopped,
		NotReady,
		Running,
	};

	// Game thread only. Resolution runs asynchronously; constructing its connect instance still touches the
	// filesystem and, while a system-service migration is pending, waits on the lifecycle locks to settle it.
	// The default instance normally settles it during startup.
	UE_API TSharedPtr<FZenServiceInstance> GetZenServiceInstance() const;

	// Refresh through GetZenServiceInstance first; this accessor does not advance resolution.
	UE_API EObservedState GetObservedState() const;

	// Discard in-flight results after invalidation; they describe state before the action.
	UE_API void InvalidateZenServiceInstance();

	// Any thread; the next game-thread refresh applies invalidation without queuing module code.
	UE_API void RequestInvalidation();

private:
	// Capture directory identity so requests can detect port recycling.
	struct FResolveResult
	{
		FZenLocalServiceState State;
		FString				  DataPath;
	};

	mutable TSharedPtr<FZenServiceInstance> CurrentInstance;
	mutable FString CurrentDataPath;
	mutable double LastRunContextCheckSeconds = 0.0;
	// Zero while responsive.
	mutable double UnresponsiveSinceSeconds = 0.0;
	mutable UE::Tasks::TTask<FResolveResult> PendingResolve;
	mutable double LastFailedResolveSeconds = 0.0;
	// Back off longer when stopped to avoid spawning zen on every widget refresh.
	mutable double ResolveRetrySeconds = 0.0;
	mutable int32 ConsecutiveNotReadyResolves = 0;
	mutable EObservedState LastObservation = EObservedState::Unknown;
	// An invalidated pending result must not restore stale state.
	mutable bool bPendingResolveStale = false;
	mutable std::atomic<bool> bInvalidationRequested{false};

	void ApplyInvalidation() const;
};

}

#undef UE_API
