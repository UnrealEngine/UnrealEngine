// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*==============================================================================================
	GarbageCollectionInternalFlags.h: Unreal realtime garbage collection internal flags helpers
===============================================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Object.h"
#include "UObject/UObjectArray.h"

namespace UE::GC::Private
{

/**
* Access to internal garbage collector rachability flags. Only GC and GC related functions can use these.
* NOTHING except GC should be manipulating reachability flags (including EInternalObjectFlags::Unreachable).
* EInternalObjectFlags::Unreachable is the ONLY reachability flag that can be safely READ by non-GC functions.
* Reading ReachableObjectFlag and MaybeUnreachableObjectFlag outside of GC is NOT THREAD SAFE.
*/
class FGCFlags
{
	/** Current EInternalObjectFlags value representing a reachable object */
	static EInternalObjectFlags ReachableObjectFlag;

	/** Current EInternalObjectFlags value representing a maybe unreachable object */
	static EInternalObjectFlags MaybeUnreachableObjectFlag;

	/** Monotonically incrementing counter, advanced each GC pass by AdvanceReachabilityPassCounter. */
	static uint32 ReachabilityPassCounter;

public:

	FORCEINLINE static void SetUnreachable(FUObjectItem* ObjectItem)
	{
		ObjectItem->AtomicallySetFlag_ForGC(EInternalObjectFlags::Unreachable);
	}

	FORCEINLINE static void SetReachable_ForGC(FUObjectItem* ObjectItem)
	{
		ObjectItem->AtomicallySetFlag_ForGC(ReachableObjectFlag);
	}

	FORCEINLINE static bool IsReachable_ForGC(const FUObjectItem* ObjectItem)
	{
		return !!(ObjectItem->GetFlagsInternal() & int32(ReachableObjectFlag));
	}

	FORCEINLINE static void SetMaybeUnreachable_ForGC(FUObjectItem* ObjectItem)
	{
		ObjectItem->AtomicallyClearFlag_ForGC(ReachableObjectFlag);
		ObjectItem->AtomicallySetFlag_ForGC(MaybeUnreachableObjectFlag);
	}

	FORCEINLINE static void ClearMaybeUnreachable_ForGC(FUObjectItem* ObjectItem)
	{
		ObjectItem->AtomicallyClearFlag_ForGC(MaybeUnreachableObjectFlag);
		ObjectItem->AtomicallySetFlag_ForGC(ReachableObjectFlag);
	}

	FORCEINLINE static bool IsMaybeUnreachable_ForGC(const FUObjectItem* ObjectItem)
	{
		return !!(ObjectItem->GetFlagsInternal() & int32(MaybeUnreachableObjectFlag));
	}

	FORCEINLINE static bool IsMaybeUnreachable_ForGC(const UObject* Object)
	{
		const FUObjectItem* ObjectItem = GUObjectArray.IndexToObjectUnsafeForGC(GUObjectArray.ObjectToIndex(Object));
		return IsMaybeUnreachable_ForGC(ObjectItem);
	}

	FORCEINLINE static bool ThisThreadAtomicallyClearedRFUnreachable(FUObjectItem* ObjectItem)
	{
		return ObjectItem->AtomicallyClearFlag_ForGC(EInternalObjectFlags::Unreachable);
	}

	FORCEINLINE static bool ThisThreadAtomicallySetFlag_ForGC(FUObjectItem* ObjectItem, EInternalObjectFlags Flag)
	{
		return ObjectItem->AtomicallySetFlag_ForGC(Flag);
	}

	FORCEINLINE static bool ThisThreadAtomicallyClearedFlag_ForGC(FUObjectItem* ObjectItem, EInternalObjectFlags Flag)
	{
		return ObjectItem->AtomicallyClearFlag_ForGC(Flag);
	}

	FORCEINLINE static void FastMarkAsReachableInterlocked_ForGC(FUObjectItem* ObjectItem)
	{
		FPlatformAtomics::InterlockedAnd(&ObjectItem->FlagsAndRefCount, ~(int64(MaybeUnreachableObjectFlag) << 32));
		FPlatformAtomics::InterlockedOr(&ObjectItem->FlagsAndRefCount, int64(ReachableObjectFlag) << 32);
	}

	/**
	 * Removes both reachability flags. GC treats objects without them as reachable and never collects them, which is how objects
	 * that are part of a cluster (other than the cluster root) are kept: their reachability is determined by the cluster root.
	 * @return true if the object had the Reachable flag. Checking and clearing is a single atomic operation, so a concurrent
	 * MarkAsReachableAtomic_ForGC either made the object reachable before (and this returns true) or fails because MaybeUnreachable is gone.
	 */
	FORCEINLINE static bool ClearReachabilityFlags_ForGC(FUObjectItem* ObjectItem)
	{
		const int64 Old = FPlatformAtomics::InterlockedAnd(&ObjectItem->FlagsAndRefCount, ~(int64(EInternalObjectFlags::ReachabilityFlag0 | EInternalObjectFlags::ReachabilityFlag1) << 32));
		return !!(FUObjectItem::GetFlagsInternal(Old) & int32(ReachableObjectFlag));
	}

	FORCEINLINE static bool HasReachabilityFlags_ForGC(const FUObjectItem* ObjectItem)
	{
		return !!(ObjectItem->GetFlagsInternal() & int32(EInternalObjectFlags::ReachabilityFlag0 | EInternalObjectFlags::ReachabilityFlag1));
	}

	/**
	 * Gives an object that has no reachability flags (an object that is part of a cluster) the Reachable flag.
	 * Faster than SetReachable_ForGC because it's a single atomic operation that never needs to retry.
	 */
	FORCEINLINE static void SetReachableFromNoReachabilityFlags_ForGC(FUObjectItem* ObjectItem)
	{
		checkSlow(!HasReachabilityFlags_ForGC(ObjectItem));
		FPlatformAtomics::InterlockedOr(&ObjectItem->FlagsAndRefCount, int64(ReachableObjectFlag) << 32);
	}

	/**
	 * Gives an object that has no reachability flags (an object that is part of a cluster) the MaybeUnreachable flag.
	 * Faster than SetMaybeUnreachable_ForGC because it's a single atomic operation that never needs to retry.
	 */
	FORCEINLINE static void SetMaybeUnreachableFromNoReachabilityFlags_ForGC(FUObjectItem* ObjectItem)
	{
		checkSlow(!HasReachabilityFlags_ForGC(ObjectItem));
		FPlatformAtomics::InterlockedOr(&ObjectItem->FlagsAndRefCount, int64(MaybeUnreachableObjectFlag) << 32);
	}

	FORCEINLINE static bool MarkAsReachableInterlocked_ForGC(FUObjectItem* ObjectItem)
	{
		const int32 FlagToClear = int32(MaybeUnreachableObjectFlag);
		if (ObjectItem->GetFlagsInternal() & FlagToClear)
		{
			int64 Old = FPlatformAtomics::InterlockedAnd(&ObjectItem->FlagsAndRefCount, ~((int64)FlagToClear << 32));
			FPlatformAtomics::InterlockedOr(&ObjectItem->FlagsAndRefCount, int64(ReachableObjectFlag) << 32);
			return FUObjectItem::GetFlagsInternal(Old) & FlagToClear;
		}
		return false;
	}

	/**
	 * Replaces MaybeUnreachable with Reachable in a single atomic operation. Unlike MarkAsReachableInterlocked_ForGC, it never sets Reachable
	 * on an object that has lost MaybeUnreachable in the meantime, so it can't leave a flag on an object that another thread is adding to
	 * a cluster (see ClearReachabilityFlags_ForGC). Used by the GC barrier, which can run on any thread.
	 * @param bOutIsClusterRoot Set to whether the object was a cluster root in the value this thread replaced. A cluster being created on another
	 * thread sets ClusterRoot with an atomic operation on the same value before it checks the root's reachability flags, so either it sees the
	 * root made reachable here or this sees ClusterRoot, which reading the cluster index separately wouldn't guarantee.
	 * @return true if this thread made the object reachable
	 */
	FORCEINLINE static bool MarkAsReachableAtomic_ForGC(FUObjectItem* ObjectItem, bool& bOutIsClusterRoot)
	{
		int64 StartValue = FPlatformAtomics::AtomicRead_Relaxed(&ObjectItem->FlagsAndRefCount);
		while (true)
		{
			const int32 StartFlagsValue = FUObjectItem::GetFlagsInternal(StartValue);
			if (!(StartFlagsValue & int32(MaybeUnreachableObjectFlag)))
			{
				return false;
			}
			const int32 NewFlagsValue = (StartFlagsValue & ~int32(MaybeUnreachableObjectFlag)) | int32(ReachableObjectFlag);
			const int64 NewValue = ((int64)NewFlagsValue << 32) | (StartValue & 0xFFFFFFFFll);
			const int64 OldValue = FPlatformAtomics::InterlockedCompareExchange(&ObjectItem->FlagsAndRefCount, NewValue, StartValue);
			if (OldValue == StartValue)
			{
				bOutIsClusterRoot = !!(StartFlagsValue & int32(EInternalObjectFlags::ClusterRoot));
				return true;
			}
			StartValue = OldValue;
		}
	}

	FORCEINLINE static constexpr ::size_t OffsetOfFlags_ForGC()
	{
		return offsetof(FUObjectItem, FlagsAndRefCount);
	}

	FORCEINLINE static void SwapReachableAndMaybeUnreachable()
	{
		// It's important to lock the global UObjectArray so that the flag swap doesn't occur while a new object is being created
		// as we set the ReachableObject flag on all newly created objects
		GUObjectArray.LockInternalArray();
		Swap(ReachableObjectFlag, MaybeUnreachableObjectFlag);
		AdvanceReachabilityPassCounter();
		GUObjectArray.UnlockInternalArray();
	}

	/**
	 * Marks the start of a new reachability analysis pass. Must be called by every pass, including ones
	 * that reset reachability flags instead of swapping them (garbage reference tracking reruns), otherwise
	 * FStructSharedMemory::MarkReachableForGCPass rejects shared structs the previous pass already visited
	 * and references held only by shared structs are dropped from the pass results.
	 * Not synchronized: call only from the GC thread, before reference collection for the pass begins.
	 */
	FORCEINLINE static void AdvanceReachabilityPassCounter()
	{
		++ReachabilityPassCounter;
		if (ReachabilityPassCounter == 0)
		{
			ReachabilityPassCounter = 1; // skip 0 sentinel
		}
	}

	FORCEINLINE static EInternalObjectFlags GetReachableFlagValue_ForGC()
	{
		return ReachableObjectFlag;
	}

	FORCEINLINE static EInternalObjectFlags GetMaybeUnreachableFlagValue_ForGC()
	{
		return MaybeUnreachableObjectFlag;
	}

	FORCEINLINE static uint32 GetReachabilityPassCounter_ForGC()
	{
		return ReachabilityPassCounter;
	}

	FORCEINLINE static bool IsIncrementalGatherUnreachableSupported()
	{
		return false;
	}
};

} // namespace UE::GC::Private