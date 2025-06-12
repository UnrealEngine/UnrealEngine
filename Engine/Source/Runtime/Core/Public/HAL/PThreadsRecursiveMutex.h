// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// HEADER_UNIT_UNSUPPORTED - Unsupported platform

#include "CoreTypes.h"

#if PLATFORM_USE_PTHREADS

#include <pthread.h>

#if defined(PTHREAD_RECURSIVE_MUTEX_INITIALIZER) && !defined(PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP)
	#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP PTHREAD_RECURSIVE_MUTEX_INITIALIZER
#endif

namespace UE
{

/**
 * A mutex that supports recursive locking.
 *
 * Prefer FRecursiveMutex.
 */
class FPThreadsRecursiveMutex final
{
public:
	FPThreadsRecursiveMutex(const FPThreadsRecursiveMutex&) = delete;
	FPThreadsRecursiveMutex& operator=(const FPThreadsRecursiveMutex&) = delete;

#if defined(PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP)
	constexpr FPThreadsRecursiveMutex() = default;
#else
	inline FPThreadsRecursiveMutex()
	{
		pthread_mutexattr_t MutexAttributes;
		pthread_mutexattr_init(&MutexAttributes);
		pthread_mutexattr_settype(&MutexAttributes, PTHREAD_MUTEX_RECURSIVE);
		pthread_mutex_init(&Mutex, &MutexAttributes);
		pthread_mutexattr_destroy(&MutexAttributes);
	}
#endif

	FORCEINLINE ~FPThreadsRecursiveMutex()
	{
		pthread_mutex_destroy(&Mutex);
	}

	FORCEINLINE bool TryLock()
	{
		return pthread_mutex_trylock(&Mutex) == 0;
	}

	FORCEINLINE void Lock()
	{
		pthread_mutex_lock(&Mutex);
	}

	FORCEINLINE void Unlock()
	{
		pthread_mutex_unlock(&Mutex);
	}

private:
#if defined(PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP)
	pthread_mutex_t Mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
#else
	pthread_mutex_t Mutex;
#endif
};

} // UE

#endif // PLATFORM_USE_PTHREADS
