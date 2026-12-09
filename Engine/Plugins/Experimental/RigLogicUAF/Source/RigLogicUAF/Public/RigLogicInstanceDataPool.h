// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RigLogicInstanceData.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/ObjectKey.h"

namespace UE::UAF
{
	/**
	 * Shared pool for FRigLogicInstanceData, keyed by (skeletal mesh, runtime snapshot). Entries are
	 * immutable once published and hold the snapshot weakly; a new snapshot gets a new entry.
	 */
	class FRigLogicInstanceDataPool
	{
	public:
		TSharedPtr<FRigLogicInstanceData> RequestData(const USkeletalMesh* SkeletalMesh, const FNamedSetSchema& NamedSet, const TSharedRef<FSharedRigRuntimeContext>& Context);

		void GarbageCollect();

	private:
		struct FKey
		{
			TObjectKey<const USkeletalMesh> Mesh;
			const FSharedRigRuntimeContext* Context = nullptr;
			const FNamedSetSchema* NamedSet = nullptr;

			bool operator==(const FKey& Other) const
			{
				return Mesh == Other.Mesh && Context == Other.Context && NamedSet == Other.NamedSet;
			}

			friend uint32 GetTypeHash(const FKey& Key)
			{
				return HashCombine(HashCombine(GetTypeHash(Key.Mesh), PointerHash(Key.Context)), PointerHash(Key.NamedSet));
			}
		};

		TMap<FKey, TSharedPtr<FRigLogicInstanceData>> Pool;
		mutable FRWLock PoolLock;
	};
	
	class FRigLogicInstanceDataPool_DEPRECATED
	{
	public:
		TMap<TWeakObjectPtr<const USkeletalMesh>, TArray<TSharedPtr<FRigLogicInstanceData_DEPRECATED>>> Datas;

		mutable FCriticalSection PoolAccessCriticalSection;

		TSharedPtr<FRigLogicInstanceData_DEPRECATED> RequestData(const UE::UAF::FReferencePose* InReferencePose);
		void FreeData(TWeakObjectPtr<const USkeletalMesh> SkeletalMesh, TSharedPtr<FRigLogicInstanceData_DEPRECATED> InData);

		void GarbageCollect();
		void Log();
	};
} // namespace UE::UAF
