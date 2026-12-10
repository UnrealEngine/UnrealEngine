// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Async/UniqueLock.h"
#include "Misc/AssertionMacros.h"
#include "Misc/NotNull.h"
#include "HAL/CriticalSection.h"

namespace UE
{
	/** DO NOT USE. Use TUniqueLock or TDynamicUniqueLock. */
	template<typename MutexType>
	class TScopeLock
	{
	public:
		UE_NONCOPYABLE(TScopeLock);

		[[nodiscard]] explicit TScopeLock(MutexType& InMutex)
			: Lock(InMutex)
		{
		}

		void Unlock()
		{
			if (Lock.OwnsLock())
			{
				Lock.Unlock();
			}
		}

	private:
		TDynamicUniqueLock<MutexType> Lock;
	};

	/** DO NOT USE. Use TUniqueLock or TDynamicUniqueLock. */
	template<typename MutexType>
	class TConditionalScopeLock
	{
	public:
		UE_NONCOPYABLE(TConditionalScopeLock);

		[[nodiscard]] explicit TConditionalScopeLock(MutexType& InMutex, bool bShouldLock)
			: Lock(InMutex, DeferLock)
		{
			if (bShouldLock)
			{
				Lock.Lock();
			}
		}

		void Unlock()
		{
			if (Lock.OwnsLock())
			{
				Lock.Unlock();
			}
		}

	private:
		TDynamicUniqueLock<MutexType> Lock;
	};

	namespace Core::Private
	{
		template<typename MutexType>
		class TScopeUnlockImpl
		{
		public:
			UE_NONCOPYABLE(TScopeUnlockImpl);

			[[nodiscard]] explicit TScopeUnlockImpl(MutexType* InMutex) : Mutex(InMutex)
			{
				if (Mutex)
				{
					Mutex->Unlock();
				}
			}

			~TScopeUnlockImpl()
			{
				if (Mutex)
				{
					Mutex->Lock();
				}
			}

		private:
			MutexType* Mutex;
		};
	}

	/**
	 * DO NOT USE. Lock with TDynamicUniqueLock and call Unlock() and Lock() on it.
	 *
	 * Unlocks the mutex on construction and locks it on destruction, without checking that the
	 * calling thread holds it.
	 */
	template<typename MutexType>
	class UE_DEPRECATED(6.0, "Lock with UE::TDynamicUniqueLock and call Unlock() and Lock() on it.") TScopeUnlock
		: private Core::Private::TScopeUnlockImpl<MutexType>
	{
	public:
		[[nodiscard]] explicit TScopeUnlock(MutexType* InMutex) : Core::Private::TScopeUnlockImpl<MutexType>(InMutex)
		{
		}
	};
}

/**
 * DO NOT USE. Use TUniqueLock or TDynamicUniqueLock.
 *
 * Implements a scope lock.
 *
 * This is a utility class that handles scope level locking. It's very useful
 * to keep from causing deadlocks due to exceptions being caught and knowing
 * about the number of locks a given thread has on a resource. Example:
 *
 * <code>
 *	{
 *		// Synchronize thread access to the following data
 *		FScopeLock ScopeLock(SyncObject);
 *		// Access data that is shared among multiple threads
 *		...
 *		// When ScopeLock goes out of scope, other threads can access data
 *	}
 * </code>
 */
class FScopeLock : private UE::TScopeLock<FCriticalSection>
{
public:
	/**
	 * Constructor that performs a lock on the synchronization object
	 *
	 * @param InSyncObject The synchronization object to manage
	 */
	[[nodiscard]] explicit FScopeLock(TNotNull<FCriticalSection*> InSyncObject) : UE::TScopeLock<FCriticalSection>(*InSyncObject)
	{
	}

	using UE::TScopeLock<FCriticalSection>::Unlock;
};

/**
 * DO NOT USE. Lock with TDynamicUniqueLock and call Unlock() and Lock() on it.
 *
 * Unlocks the critical section on construction and locks it on destruction, without checking
 * that the calling thread holds it.
 */
class UE_DEPRECATED(6.0, "Lock with UE::TDynamicUniqueLock and call Unlock() and Lock() on it.") FScopeUnlock
	: private UE::Core::Private::TScopeUnlockImpl<FCriticalSection>
{
public:
	/**
	 * Constructor that performs a unlock on the synchronization object
	 *
	 * @param InSyncObject The synchronization object to manage, can be null.
	 */
	[[nodiscard]] explicit FScopeUnlock(FCriticalSection* InSyncObject) : UE::Core::Private::TScopeUnlockImpl<FCriticalSection>(InSyncObject)
	{
	}
};
