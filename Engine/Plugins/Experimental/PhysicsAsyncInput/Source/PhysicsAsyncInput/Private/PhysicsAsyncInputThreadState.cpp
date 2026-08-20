// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsAsyncInputThreadState.h"

#include "Misc/ScopeLock.h"
#include "PhysicsPlayerInputListenerSubsystem.h"
#include "UObject/GarbageCollection.h"

void FPhysicsAsyncInputThreadState::EvaluateOnPhysicsThread(float DeltaSeconds)
{
	if (!bPhysicsEvaluationActive.load(std::memory_order_acquire))
	{
		return;
	}

	FScopeLock Lock(&EvaluationLock);

	// Re-check under the lock: deactivation flips the flag while holding it.
	if (!bPhysicsEvaluationActive.load(std::memory_order_relaxed))
	{
		return;
	}

	FGCScopeTryGuard GCGuard;
	if (!GCGuard.LockSucceeded())
	{
		return;
	}

	OwnerSubsystem->EvaluateInput_PhysicsThread(DeltaSeconds);
}
