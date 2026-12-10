// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "AutoRTFM/Defines.h"
#include "HAL/Platform.h"
#include <type_traits>

#define UE_API CORE_API

namespace UE::Private::TransactionallySafeMutexPool
{

// The number of times our transactionally safe mutices will call `Yield` below before
// aborting and retrying the entire transaction nest. We want this number to be small
// enough that when we've already effectively deadlocked the system we abandon the
// transaction nest, unlock the locks, and let the other threads continue, but large
// enough that we don't just immediately pay the high cost of retrying transactions.
constexpr unsigned SpinLimit = 29;

// Yield the process. We expose this here to prevent circular dependencies when trying
// to include "HAL/PlatformProcess.h" into the transactionally safe mutex headers.
UE_API void Yield();

// The size of an object in the allocator pool is 16 bytes. This value is chosen to match
// `sizeof(FTransactionallySafeRecursiveMutex::FState)`. The other transactionally-safe
// mutexes have state objects which also fit into 16 bytes or less.
constexpr size_t PooledObjectSize = 16;

/** Takes `PooledObjectSize` raw bytes from our mutex pool. */
UE_API void* Allocate();

/** Constructs a new state object, taking it from the pool. */
template <typename T, typename... ArgsType>
	requires (sizeof(T) <= PooledObjectSize)
UE_REWRITE T* New(ArgsType&&... Args)
{
	return new (UE::Private::TransactionallySafeMutexPool::Allocate()) T(std::forward<ArgsType>(Args)...);
}

/** Returns `PooledObjectSize` raw bytes to the mutex pool. */
UE_API void Free(void* Ptr);

/** Destroys one state object, returning it to the pool. */
template <typename T>
	requires (sizeof(T) <= PooledObjectSize)
UE_REWRITE void Delete(T* Ptr)
{
	Ptr->~T();
	UE::Private::TransactionallySafeMutexPool::Free(Ptr);
}

#if !UE_BUILD_SHIPPING
/** Returns the number of objects currently allocated from the pool. Intended for testing. */
UE_API int GetNumUsed();
#endif

} // namespace UE::Private::TransactionallySafeMutexPool

#undef UE_API
