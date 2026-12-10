// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "CoreTypes.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogMacros.h"
#include "Instrumentation/Defines.h"

DECLARE_LOG_CATEGORY_EXTERN(LogSanitizerCommon, Log, All);

namespace UE::Sanitizer::CommonBase
{
	// A read-write lock that doesn't put the thread into a WAIT state but instead repeatedly tries to acquire the lock.
	// This version is customized to remove instrumentation and be as optimized as possible for instrumentation purpose.
	// FPlatformAtomics are used to make sure all atomics are inlined.
	// std::atomic often end up causing calls into non-inlined instrumented functions that causes costly reentrancy.
	class FRWSpinLock
	{
	public:
		UE_NONCOPYABLE(FRWSpinLock);

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE FRWSpinLock() = default;

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE bool TryWriteLock()
		{
			return FPlatformAtomics::InterlockedCompareExchange((volatile int32*)&Lock, UINT32_MAX, 0) == 0;
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE void WriteLock()
		{
			while (!TryWriteLock())
			{
				// Reduce contention by doing a simple relaxed read to see if we have a chance of being able to lock.
				while (Lock != 0)
				{
					FPlatformProcess::Yield();
				}
			}
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE void WriteUnlock()
		{
			Lock = 0;
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE bool TryReadLock()
		{
			uint32 LocalValue = Lock;
			// Check to make sure we don't already have a write lock or that we've not reached the limit of reader locks.
			if (LocalValue >= UINT32_MAX - 1)
			{
				return false;
			}

			return FPlatformAtomics::InterlockedCompareExchange((volatile int32*)&Lock, LocalValue + 1, LocalValue) == LocalValue;
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE void ReadUnlock()
		{
			FPlatformAtomics::InterlockedDecrement((volatile int32*)&Lock);
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE void ReadLock()
		{
			while (!TryReadLock())
			{
				FPlatformProcess::Yield();
			}
		}

	private:
		volatile uint32 Lock = 0;
	};

	template<typename MutexType>
	class TReadScopeLock
	{
	public:
		UE_NONCOPYABLE(TReadScopeLock);

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE TReadScopeLock(MutexType& InMutex)
			: Mutex(InMutex)
		{
			Mutex.ReadLock();
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE ~TReadScopeLock()
		{
			Mutex.ReadUnlock();
		}

	private:
		MutexType& Mutex;
	};

	template<typename MutexType>
	class TWriteScopeLock
	{
	public:
		UE_NONCOPYABLE(TWriteScopeLock);

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE TWriteScopeLock(MutexType& InMutex)
			: Mutex(InMutex)
		{
			Mutex.WriteLock();
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE ~TWriteScopeLock()
		{
			Mutex.WriteUnlock();
		}

	private:
		MutexType& Mutex;
	};

	enum class ERWScopeLockType
	{
		SLT_ReadOnly = 0,
		SLT_Write,
	};

	template<typename MutexType>
	class TRWScopeLock
	{
	public:
		UE_NONCOPYABLE(TRWScopeLock);

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE TRWScopeLock(MutexType& InMutex, ERWScopeLockType InLockType)
			: Mutex(InMutex)
			, LockType(InLockType)
		{
			if (LockType == ERWScopeLockType::SLT_ReadOnly)
			{
				Mutex.ReadLock();
			}
			else
			{
				Mutex.WriteLock();
			}
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE ~TRWScopeLock()
		{
			if (LockType == ERWScopeLockType::SLT_ReadOnly)
			{
				Mutex.ReadUnlock();
			}
			else
			{
				Mutex.WriteUnlock();
			}
		}

	private:
		MutexType& Mutex;
		ERWScopeLockType LockType;
	};

	// Set while a backend is resetting the shadow memory. Memory accesses that need the shadow
	// (including the page-fault handler committing shadow pages) throttle on this so the resetting
	// thread is not starved and the shadow bitmap is not modified mid-reset.
	extern volatile bool bIsResettingShadow;
	// Id of the thread that performs the shadow reset so it is exempt from the throttling.
	// Not a thread_local because the throttling also runs on exiting threads whose thread_local
	// storage has already been freed.
	extern volatile uint32 ResettingShadowThreadId;
}

#endif // USING_INSTRUMENTATION
