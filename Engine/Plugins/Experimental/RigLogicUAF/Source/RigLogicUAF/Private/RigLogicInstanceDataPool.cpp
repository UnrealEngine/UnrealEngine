// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigLogicInstanceDataPool.h"
#include "RigLogicUAF.h"

namespace UE::UAF
{
	TSharedPtr<FRigLogicInstanceData> FRigLogicInstanceDataPool::RequestData(const USkeletalMesh* InSkeletalMesh, const FNamedSetSchema& NamedSet, const TSharedRef<FSharedRigRuntimeContext>& Context)
	{
		LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

		const FKey Key{TObjectKey<const USkeletalMesh>(InSkeletalMesh), &Context.Get(), &NamedSet};

		// The key holds a raw address that can be recycled after the snapshot dies, so a hit must also
		// pin to the requested snapshot.
		auto MatchesRequestedSnapshot = [&Context, &NamedSet](const TSharedPtr<FRigLogicInstanceData>& Entry)
		{
			return Entry.IsValid() && Entry->DNAContext.RigRuntimeContext.Pin() == Context && Entry->HasCompatibleSchema(NamedSet);
		};

		{
			FRWScopeLock ReadLock(PoolLock, SLT_ReadOnly);
			if (const TSharedPtr<FRigLogicInstanceData>* Found = Pool.Find(Key); Found && MatchesRequestedSnapshot(*Found))
			{
				return *Found;
			}
		}

		// Build outside the lock (name lookups per joint / curve); a losing racer just uses the winner's.
		TSharedPtr<FRigLogicInstanceData> NewEntry = MakeShared<FRigLogicInstanceData>();
		NewEntry->Init(InSkeletalMesh, NamedSet, Context);

		FRWScopeLock WriteLock(PoolLock, SLT_Write);
		if (const TSharedPtr<FRigLogicInstanceData>* Found = Pool.Find(Key))
		{
			if (MatchesRequestedSnapshot(*Found))
			{
				return *Found;
			}
			Pool.Remove(Key);
		}

		for (auto It = Pool.CreateIterator(); It; ++It)
		{
			if (It->Key.Mesh == Key.Mesh && (!It->Value.IsValid() || !It->Value->DNAContext.RigRuntimeContext.IsValid()))
			{
				It.RemoveCurrent();
			}
		}

		Pool.Add(Key, NewEntry);
		return NewEntry;
	}

	void FRigLogicInstanceDataPool::GarbageCollect()
	{
		LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
		FRWScopeLock WriteLock(PoolLock, SLT_Write);

		for (auto It = Pool.CreateIterator(); It; ++It)
		{
			const bool bMeshGone = !It->Key.Mesh.ResolveObjectPtr();
			const bool bSnapshotGone = !It->Value.IsValid() || !It->Value->DNAContext.RigRuntimeContext.IsValid();
			const bool bSchemaGone = It->Value.IsValid() && !It->Value->MappingAttributeSchema.IsValid();
			if (bMeshGone || bSnapshotGone || bSchemaGone)
			{
				It.RemoveCurrent();
			}
		}
	}
	
	// ---------------------------------------------------------------------------
	// Deprecated rig logic instance data
	// ---------------------------------------------------------------------------
	
	TSharedPtr<FRigLogicInstanceData_DEPRECATED> FRigLogicInstanceDataPool_DEPRECATED::RequestData(const UE::UAF::FReferencePose* InReferencePose)
	{
		LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

		// Only lock while searching
		{
			FScopeLock Lock(&PoolAccessCriticalSection);

			if (TArray<TSharedPtr<FRigLogicInstanceData_DEPRECATED>>* Found = Datas.Find(InReferencePose->SkeletalMesh))
			{
				if (!Found->IsEmpty())
				{
					TSharedPtr<FRigLogicInstanceData_DEPRECATED> Recycled = Found->Pop();
					Lock.Unlock();
					Recycled->Init(InReferencePose);
					return Recycled;
				}
			}
		}
		// We don't need to keep things locked here as we're creating a new object
		// Initializing a new data is not a lightweight operation, so be sure to close the lock first.

		// We don't have any pool datas in the array yet. Create a new one.
		TSharedPtr<FRigLogicInstanceData_DEPRECATED> NewObject = TSharedPtr<FRigLogicInstanceData_DEPRECATED>(new FRigLogicInstanceData_DEPRECATED());
		NewObject->Init(InReferencePose);
		return NewObject;
	}

	void FRigLogicInstanceDataPool_DEPRECATED::FreeData(TWeakObjectPtr<const USkeletalMesh> SkeletalMesh, TSharedPtr<FRigLogicInstanceData_DEPRECATED> InData)
	{
		LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
		FScopeLock Lock(&PoolAccessCriticalSection);

		// Do we have an element for the given skel mesh?
		TArray<TSharedPtr<FRigLogicInstanceData_DEPRECATED>>* Found = Datas.Find(SkeletalMesh);
		if (!Found)
		{
			// We don't. Create a new one and add the instance data to it.
			TArray<TSharedPtr<FRigLogicInstanceData_DEPRECATED>> NewArray;
			NewArray.Add(InData);
			Datas.Add(SkeletalMesh, NewArray);
		}
		else
		{
			// Found one, just add the instance data back in.
			Found->Add(InData);
		}
	}

	void FRigLogicInstanceDataPool_DEPRECATED::GarbageCollect()
	{
		LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
		FScopeLock Lock(&PoolAccessCriticalSection);

		for (auto Iterator = Datas.CreateIterator(); Iterator; ++Iterator)
		{
			// Remove cached instance datas for skeletal meshes that are not loaded anymore.
			if (!Iterator->Key.IsValid())
			{
				Iterator.RemoveCurrent();
			}
		}
	}

	void FRigLogicInstanceDataPool_DEPRECATED::Log()
	{
		FScopeLock Lock(&PoolAccessCriticalSection);

		UE_LOGF(LogRigLogicUAF, Display, "Pool data:");
		uint32 Counter = 0;
		for (auto Iterator = Datas.CreateIterator(); Iterator; ++Iterator)
		{
			if (Iterator->Key.IsValid())
			{
				const USkeletalMesh* SkeletalMesh = Iterator->Key.Get();
				UE_LOGF(LogRigLogicUAF, Display, "   - Skeletal Mesh %ls:", *SkeletalMesh->GetPathName());

				const TArray<TSharedPtr<FRigLogicInstanceData_DEPRECATED>>& InstanceDataArray = Iterator->Value;
				for (int32 i = 0; i < InstanceDataArray.Num(); ++i)
				{
					UE_LOGF(LogRigLogicUAF, Display, "      + InstanceData %i (0x%lld):", i, InstanceDataArray[i].Get());
				}
			}
			else
			{
				UE_LOGF(LogRigLogicUAF, Warning, "Entry %i linked to an invalid skeletal mesh.", Counter);
			}
			Counter++;
		}
	}
} // namespace UE::UAF
