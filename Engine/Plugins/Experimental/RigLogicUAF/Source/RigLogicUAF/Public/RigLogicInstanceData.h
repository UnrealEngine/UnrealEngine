// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DNAIndexMapping.h"
#include "RigInstance.h"
#include "LODPose.h"
#include "Engine/SkeletalMesh.h"
#include "UAF/Attributes/NamedSetSchema.h"
#include "UAF/Attributes/UAFAttributeSchema.h"

struct FSharedRigRuntimeContext;
struct FDNAIndexMapping;
struct FReferenceSkeleton;

namespace UE::UAF
{
	/** Snapshot a pool entry was built against. Weak so an idle entry cannot pin an evicted FRigLogic. */
	struct FRigLogicDNAContext
	{
		TWeakPtr<FSharedRigRuntimeContext> RigRuntimeContext;

		/** Mapping for (this mesh, this snapshot). Owned by the snapshot's own cache; small. */
		TSharedPtr<FDNAIndexMapping> DNAIndexMapping;
	};

	/** Maps a RigLogic joint index to a bone index in a pose (value bundle's bone transform map). */
	struct FRigLogicBoneMapping
	{
		uint16 RigLogicJointIndex;
		uint16 BoneIndex;   // FAttributeSetIndex stored compactly for cache density
	};

	/** Maps a driver bone from a pose to its RigLogic control attribute indices. */
	struct FDriverJointMapping
	{
		uint16 BoneIndex;   // FAttributeSetIndex stored compactly for cache density
		int32 DNAJointIndex;
		int32 RotationX;
		int32 RotationY;
		int32 RotationZ;
		int32 RotationW;
	};

	/**
	 * Pre-cached curve index mapping: DNA curve element index to FAttributeSetIndex in the float typed set.
	 * Built once during Init, used per frame to avoid repeated FindIndex binary searches.
	 * Elements are in the same order as the source FCachedIndexedCurve's ForEachElement iteration.
	 */
	using FCachedCurveIndexMap = TArray<FAttributeSetIndex>;

	/**
	 * Instance data for the new AnimNode/AnimOp evaluation path.
	 * Pooled per skeletal mesh via FRigLogicInstanceDataPool.
	 */
	struct FRigLogicInstanceData
	{
		/** Shared DNA context (rig runtime context + index mapping + LOD count). */
		FRigLogicDNAContext DNAContext;

		// Mappings carry attribute indices for one named set's layout; reuse only for that layout.
		const FNamedSetSchema* MappingNamedSet = nullptr;
		TWeakObjectPtr<const UUAFAttributeSchema> MappingAttributeSchema;

		bool HasCompatibleSchema(const FNamedSetSchema& NamedSet) const
		{
			return MappingNamedSet == &NamedSet && MappingAttributeSchema.IsValid() && MappingAttributeSchema.Get() == NamedSet.GetAttributeSchema().Get();
		}

		/** Per-LOD bone mappings: RigLogic joint -> pose via FAttributeSetIndex. */
		TArray<TArray<FRigLogicBoneMapping>> BoneMappingsPerLOD;

		/** Per-LOD sparse driver joint mappings (not all quaternion attributes present). */
		TArray<TArray<FDriverJointMapping>> SparseDriverMappingsPerLOD;

		/** Per-LOD dense driver joint mappings (all quaternion attributes guaranteed). */
		TArray<TArray<FDriverJointMapping>> DenseDriverMappingsPerLOD;

		/** Pre-cached curve to pose via FAttributeSetIndex mappings, built once to avoid per-frame FindIndex calls. */
		FCachedCurveIndexMap ControlCurveIndexMap;
		FCachedCurveIndexMap MLMaskCurveIndexMap;
		TArray<FCachedCurveIndexMap> MorphTargetCurveIndexMapPerLOD;
		TArray<FCachedCurveIndexMap> MaskMultiplierCurveIndexMapPerLOD;

		/** Built once per (mesh, snapshot) by the pool; immutable afterwards. */
		void Init(const USkeletalMesh* SkeletalMesh, const FNamedSetSchema& NamedSet, const TSharedRef<FSharedRigRuntimeContext>& Context);

	private:
		void InitBoneMappings(const FReferenceSkeleton& RefSkeleton, const FTypedSetSchema& BoneTypedSet);
		void InitDriverJointMappings(const FReferenceSkeleton& RefSkeleton, const FTypedSetSchema& BoneTypedSet);
		void InitCurveIndexMaps(const FTypedSetSchema* FloatTypedSet);
	};
} // namespace UE::UAF

// ---------------------------------------------------------------------------
// Deprecated types
// ---------------------------------------------------------------------------

namespace UE::UAF
{
	struct FRigLogicBoneMapping_DEPRECATED
	{
		uint16 RigLogicJointIndex; /** RigLogic joint index based on the internal RigLogic skeleton. Bone indices differ from the skeleton or skeletal mesh bone indices and need translation. */
		int32 PoseBoneIndex; /** Pose bone index based on the given LOD level. */
	};

	struct FPoseBoneControlAttributeMapping_DEPRECATED
	{
		int32 PoseBoneIndex; /** Pose bone index based on the given LOD level. */
		int32 DNAJointIndex;
		int32 RotationX;
		int32 RotationY;
		int32 RotationZ;
		int32 RotationW;
	};

	// DEPRECATED: Instance data for the old Trait/Task evaluation path.
	// New code should use FRigLogicInstanceData (below) which works with the new AnimNode/AnimOp attribute system.
	struct FRigLogicInstanceData_DEPRECATED
	{
		/** Weak so an idle pooled entry cannot pin an evicted FRigLogic; the task pins it per Execute. */
		TWeakPtr<FSharedRigRuntimeContext> CachedRigRuntimeContext;

		TSharedPtr<FDNAIndexMapping> CachedDNAIndexMapping;

		/** Bone index mapping from a RigLogic joint index to the reference skeleton bone index, one per LOD level. */
		TArray<TArray<FRigLogicBoneMapping_DEPRECATED>> RigLogicToSkeletonBoneIndexMappingPerLOD;

		TArray<TArray<FPoseBoneControlAttributeMapping_DEPRECATED>> SparseDriverJointsToControlAttributesMapPerLOD;
		TArray<TArray<FPoseBoneControlAttributeMapping_DEPRECATED>> DenseDriverJointsToControlAttributesMapPerLOD;

		uint32 NumLODs = 0;

		void Init(const UE::UAF::FReferencePose* ReferencePose);

	private:
		void InitBoneIndexMapping(const UE::UAF::FReferencePose* ReferencePose);
		void InitSparseAndDenseDriverJointMapping(const UE::UAF::FReferencePose* ReferencePose);
	};
} // namespace UE::UAF