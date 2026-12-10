// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/RecursiveMutex.h"
#include "Async/SharedMutex.h"
#include "HAL/PlatformMutex.h"

namespace UE
{

/**
 * Adapter for FPlatformSharedMutex to the API expected for FRWLock.
 */
class FPlatformRWLock final
{
public:
	UE_REWRITE bool TryWriteLock()
	{
		return Mutex.TryLock();
	}

	UE_REWRITE void WriteLock()
	{
		Mutex.Lock();
	}

	UE_REWRITE void WriteUnlock()
	{
		Mutex.Unlock();
	}

	UE_REWRITE bool TryReadLock()
	{
		return Mutex.TryLockShared();
	}

	UE_REWRITE void ReadLock()
	{
		Mutex.LockShared();
	}

	UE_REWRITE void ReadUnlock()
	{
		Mutex.UnlockShared();
	}

private:
	FSharedMutex Mutex;
};

} // UE

/** DO NOT USE. Prefer UE::FRecursiveMutex. Alias for a mutex that supports recursive locking and may not be fair. */
using FCriticalSection = UE::FRecursiveMutex;

/** DO NOT USE. Prefer UE::FSharedMutex. Alias for a shared mutex that does not support recursive locking and may not be fair. */
using FRWLock = UE::FPlatformRWLock;

/** DO NOT USE. Prefer UE::FPlatformSystemWideMutex. Alias for a system-wide (cross-process) mutex that does not support recursive locking and may not be fair. */
using FSystemWideCriticalSection = UE::FPlatformSystemWideMutex;
