// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformMutex.h"

namespace UE
{

/**
 * Adapter for FPlatformSharedMutex to the API expected for FRWLock.
 */
class FPlatformRWLock : private FPlatformSharedMutex
{
public:
	using FPlatformSharedMutex::FPlatformSharedMutex;

	FORCEINLINE bool TryWriteLock()
	{
		return FPlatformSharedMutex::TryLock();
	}

	FORCEINLINE void WriteLock()
	{
		FPlatformSharedMutex::Lock();
	}

	FORCEINLINE void WriteUnlock()
	{
		FPlatformSharedMutex::Unlock();
	}

	FORCEINLINE bool TryReadLock()
	{
		return FPlatformSharedMutex::TryLockShared();
	}

	FORCEINLINE void ReadLock()
	{
		FPlatformSharedMutex::LockShared();
	}

	FORCEINLINE void ReadUnlock()
	{
		FPlatformSharedMutex::UnlockShared();
	}
};

} // UE

/** Alias for a mutex that supports recursive locking and may not be fair. */
using FCriticalSection = UE::FPlatformRecursiveMutex;

/** Alias for a shared mutex that does not support recursive locking and may not be fair. */
using FRWLock = UE::FPlatformRWLock;

/** Alias for a system-wide (cross-process) mutex that does not support recursive locking and may not be fair. */
using FSystemWideCriticalSection = UE::FPlatformSystemWideMutex;
