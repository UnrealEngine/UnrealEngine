// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DNAIndexMapping.h"
#include "DNAReader.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "RigLogic.h"

class USkeletalMesh;
class USkeleton;

struct FSharedRigRuntimeContext
{
	template <typename T>
	struct TNestedArray
	{
		TArray<T> Values;
	};

	// Redundant but stored here as well so the runtime context can be updated / queried atomically
	TSharedPtr<IDNAReader> DNAReader;

	/** RigLogic itself is stateless, and is designed to be shared between
	  * multiple rig instances based on the same DNA.
	**/
	TSharedPtr<FRigLogic> RigLogic;

	/** Cached joint indices that need to be updated for each LOD **/
	TArray<TNestedArray<uint16>> VariableJointIndicesPerLOD;

	TArray<FQuat> InverseNeutralJointRotations;

	struct FMeshSkeletonKey
	{
		TWeakObjectPtr<const USkeletalMesh> SkeletalMesh;
		TWeakObjectPtr<const USkeleton> Skeleton;

		bool operator==(const FMeshSkeletonKey& Other) const
		{
			return SkeletalMesh == Other.SkeletalMesh && Skeleton == Other.Skeleton;
		}

		friend uint32 GetTypeHash(const FMeshSkeletonKey& Instance)
		{
			return HashCombine(GetTypeHash(Instance.SkeletalMesh), GetTypeHash(Instance.Skeleton));
		}
	};

	// Index mappings are per snapshot so a new FRigLogic can never be paired with stale mappings.
	mutable FTransactionallySafeRWLock MappingLock;
	mutable TMap<FMeshSkeletonKey, TSharedPtr<FDNAIndexMapping>> IndexMappings;

	RIGLOGICMODULE_API TSharedPtr<FDNAIndexMapping> GetOrCreateIndexMapping(const USkeleton* Skeleton, const USkeletalMesh* SkeletalMesh) const;

	// Deprecated default constructor for ABI compatibility
	UE_DEPRECATED(5.8, "Default constructor is deprecated. Use the explicit constructor instead.")
	FSharedRigRuntimeContext();

	FSharedRigRuntimeContext(TSharedPtr<IDNAReader> InBehaviorReader, TSharedPtr<FRigLogic> InRigLogic);
	void CacheVariableJointIndices();
	void CacheInverseNeutralJointRotations();

};
