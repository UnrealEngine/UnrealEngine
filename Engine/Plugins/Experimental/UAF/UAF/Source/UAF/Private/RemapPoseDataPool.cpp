// Copyright Epic Games, Inc. All Rights Reserved.

#include "RemapPoseDataPool.h"
#include "ReferencePose.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"

namespace UE::UAF
{

FRemapPoseDataPool& FRemapPoseDataPool::Get()
{
	static FRemapPoseDataPool Instance;
	return Instance;
}

const FRemapPoseData& FRemapPoseDataPool::GetRemapData(const FReferencePose& InSourceRefPose, const FReferencePose& InTargetRefPose)
{
	const FRefPosePair Key{ &InSourceRefPose, &InTargetRefPose };

	// Fast path: shared lock for lookup (concurrent, no contention).
	{
		UE::TSharedLock ReadLock(PoolLock);
		if (TUniquePtr<FRemapPoseData>* Found = Pool.Find(Key))
		{
			FRemapPoseData& Entry = **Found;
			if (!Entry.ShouldReinit(InSourceRefPose, InTargetRefPose))
			{
				return Entry;
			}
			// Needs reinit, fall through to write lock.
		}
	}

	// Slow path: exclusive lock for creation or reinit.
	// If multiple threads race here with the same key, the first one creates/reinits
	// and subsequent ones find the existing entry with ShouldReinit() == false.
	{
		UE::TUniqueLock WriteLock(PoolLock);
		TUniquePtr<FRemapPoseData>& Entry = Pool.FindOrAdd(Key);
		if (!Entry)
		{
			Entry = MakeUnique<FRemapPoseData>();
		}

		if (Entry->ShouldReinit(InSourceRefPose, InTargetRefPose))
		{
			Entry->Reinit(InSourceRefPose, InTargetRefPose);
		}

		return *Entry;
	}
}

void FRemapPoseDataPool::GarbageCollect()
{
	UE::TUniqueLock WriteLock(PoolLock);
	for (auto It = Pool.CreateIterator(); It; ++It)
	{
		const FRefPosePair& Key = It.Key();
		if (!Key.Source->SkeletalMesh.IsValid() || !Key.Target->SkeletalMesh.IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

} // namespace UE::UAF
