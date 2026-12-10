// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/SparseSet.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectKey.h"

#define UE_API TAKESCORE_API

namespace UE::TakesCore
{

/** Object keys from which keys of objects that no longer exist are removed a few at a time. */
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FObjectKeySet
{
public:
	/** Adds InKey. */
	UE_API void Add(FObjectKey InKey);

	/** @return True if InKey is in the set. */
	UE_API bool Contains(FObjectKey InKey) const;

	/**
	 * Removes InKey.
	 *
	 * @return True if it was in the set.
	 */
	UE_API bool Remove(FObjectKey InKey);

	/**
	 * Checks up to InBudget entries, continuing from the previous sweep, and removes those whose object no longer exists.
	 *
	 * @param InBudget	Number of entries to check.
	 */
	UE_API void Sweep(int32 InBudget);

	/** @return True if enough entries have been removed to make releasing their memory worthwhile. */
	UE_API bool NeedsReclaim() const;

	/** Releases memory left by removed entries. Costs time proportional to the number of entries. */
	UE_API void Reclaim();

	/** @return The number of keys in the set. */
	int32 Num() const
	{
		return Keys.Num();
	}

	/** @return The memory allocated by the set, in bytes. */
	SIZE_T GetAllocatedSize() const
	{
		return Keys.GetAllocatedSize();
	}

private:
	/** Sparse, so an entry keeps its index when others are removed, which the incremental sweep relies on. */
	TSparseSet<FObjectKey> Keys;

	/** Index at which the next sweep resumes. */
	int32 SweepCursor = 0;

	/** Entries removed since memory was last reclaimed. */
	int32 NumRemovedSinceReclaim = 0;
};

} // namespace UE::TakesCore

#undef UE_API
