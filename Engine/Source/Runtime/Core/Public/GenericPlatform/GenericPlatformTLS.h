// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_EXTENDED_TLS

namespace GenericPlatformTLS_Private
{
	inline constexpr uint32 MaxSlots = PLATFORM_MAX_NUM_TLS_SLOTS; // how many slots are available
	UE_DEPRECATED(6.0, "Thread count no longer requires a static limit. Parameters that control the new algorithm are declared privately in GenericPlatformTLS.cpp.")
	inline constexpr uint32 MaxThreads = 999999;
}

#endif

/**
 * It should be possible to provide a generic implementation as long as a threadID is provided. We don't do that yet.
 */
struct FGenericPlatformTLS
{
	static const uint32 InvalidTlsSlot = 0xFFFFFFFF;

	/**
	 * Return false if this is an invalid TLS slot
	 * @param SlotIndex the TLS index to check
	 * @return true if this looks like a valid slot
	 */
	static UE_FORCEINLINE_HINT bool IsValidTlsSlot(uint32 SlotIndex)
	{
		return SlotIndex != InvalidTlsSlot;
	}
	
#if WITH_EXTENDED_TLS
	/**
	 * Custom cross-platform dynamic TLS implementation because we hit OS TLS slot limit on many platforms.
	 * 
	 * Allocating and freeing slots can be contended, getting and setting a slot value is fast but has an additional
	 * indirection compared with OS TLS.
	 *
	 * Provides allocate/free functions for threads and slots. Each thread has an array of void* indexed by slot,
	 * each slot is owned by a client that calls TryAllocSlot, and each thread data provides the per-thread intptr_t to
	 * that client.
	 * 
	 * The number of slots is bounded by MaxSlots.
	 * The number of threads is algorithmically unbounded; it allocates dynamically as necessary. But it has some 
	 * some performance and memory parameters that can be set per platform and might apply a maximum.
	 * Memory footprint is (roughly): MaxSlots * 4B + ThreadCount * 24B + MaxSlots * ThreadCount * 8B
	 *
	 * Implementation is hidden in a subclass; GetSingleton always returns FSingletonImpl and the FSingleton& is
	 * static-casted to FSingletonImpl& in each function.
	 * 
	 * Functions are not marked as CORE_API because they should only be used by code within the Core module.
	 */
	class FSingleton
	{
	public:
		void** AllocThreadStorage();
		void FreeThreadStorage(void** ThreadStorage);

		uint32 TryAllocSlot(uint32& OutIndex);
		void FreeSlot(uint32 SlotIndex);

		UE_DEPRECATED(6.0, "Call TryAllocSlot instead.")
		uint32 AllocSlot();
	};

	/**
	 * Return the global instance of the FSingleton.
	 * Not marked as CORE_API because this function should only be used by code within the Core module.
	 */
	static FSingleton& GetSingleton();
#endif

#if 0 // provided for reference: the per-platform interface for PlatformTLS
	/**
	 * Returns the currently executing thread's id
	 */
	static UE_FORCEINLINE_HINT uint32 GetCurrentThreadId(void)
	{
	}

	/**
	 * Allocates a thread local store slot
	 */
	static UE_FORCEINLINE_HINT uint32 AllocTlsSlot(void)
	{
	}

	/**
	 * Sets a value in the specified TLS slot
	 *
	 * @param SlotIndex the TLS index to store it in
	 * @param Value the value to store in the slot
	 */
	static UE_FORCEINLINE_HINT void SetTlsValue(uint32 SlotIndex,void* Value)
	{
	}

	/**
	 * Reads the value stored at the specified TLS slot
	 *
	 * @return the value stored in the slot
	 */
	static UE_FORCEINLINE_HINT void* GetTlsValue(uint32 SlotIndex)
	{
	}

	/**
	 * Frees a previously allocated TLS slot
	 *
	 * @param SlotIndex the TLS index to store it in
	 */
	static UE_FORCEINLINE_HINT void FreeTlsSlot(uint32 SlotIndex)
	{
	}
#endif
};
