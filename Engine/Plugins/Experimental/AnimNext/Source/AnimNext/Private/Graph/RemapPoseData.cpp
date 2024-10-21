// Copyright Epic Games, Inc. All Rights Reserved.

#include "RemapPoseData.h"
#include "AnimNextStats.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"

DEFINE_STAT(STAT_AnimNext_RemapPose_Mesh2Mesh);

bool FRemapPoseData::ShouldReinit(const UE::AnimNext::FReferencePose& InSourceRefPose,
	const UE::AnimNext::FReferencePose& InTargetRefPose) const
{
	if (!SourceRefPose || !TargetRefPose)
	{
		// First time use.
		return true;
	}

	if (InSourceRefPose.SkeletalMesh != SourceRefPose->SkeletalMesh)
	{
		// Source mesh changed.
		return true;
	}

	if (InTargetRefPose.SkeletalMesh != TargetRefPose->SkeletalMesh)
	{
		// Target mesh changed.
		return true;
	}

	return false;
}

void FRemapPoseData::Reinit(const UE::AnimNext::FReferencePose& InSourceRefPose,
	const UE::AnimNext::FReferencePose& InTargetRefPose)
{
	SourceRefPose = &InSourceRefPose;
	TargetRefPose = &InTargetRefPose;

	const USkeletalMesh* SourceSkeletalMesh = InSourceRefPose.SkeletalMesh.Get();
	const USkeleton* SourceSkeleton = SourceSkeletalMesh->GetSkeleton();
	const FReferenceSkeleton& SourceRefSkeleton = SourceSkeleton->GetReferenceSkeleton();

	const USkeletalMesh* TargetSkeletalMesh = InTargetRefPose.SkeletalMesh.Get();
	const FReferenceSkeleton& TargetRefSkeleton = TargetSkeletalMesh->GetRefSkeleton();
	const int32 TargetNumLODLevels = TargetSkeletalMesh->GetLODNum();

	SourceToTargetBoneIndexMapPerLOD.Empty();
	SourceToTargetBoneIndexMapPerLOD.AddDefaulted(TargetNumLODLevels);

	for (int32 LODLevel = 0; LODLevel < TargetNumLODLevels; ++LODLevel)
	{
		const TArrayView<const FBoneIndexType> SourceSkeletonIndexToPoseIndex = InSourceRefPose.GetSkeletonBoneIndexToLODBoneIndexMap(LODLevel); // skeleton -> pose
		const TArrayView<const FBoneIndexType> TargetPoseToMeshBoneIndexMap = InTargetRefPose.GetLODBoneIndexToMeshBoneIndexMap(LODLevel); // pose -> mesh
		const int32 SourceNumBonesInLOD = SourceRefPose->GetNumBonesForLOD(LODLevel);

		// Iterate over the bones present in the given LOD on the target skeleton.
		// These bones are candidates for our mapping table, only the bones from the target skeleton that are available in the source skeleton are of interest.
		for (FBoneIndexType BoneIndex = 0; BoneIndex < TargetPoseToMeshBoneIndexMap.Num(); ++BoneIndex)
		{
			const FName BoneName = TargetRefSkeleton.GetBoneName(TargetPoseToMeshBoneIndexMap[BoneIndex]);
			const int32 SourceSkeletonBoneIndex = SourceRefSkeleton.FindBoneIndex(BoneName);

			// Is the current bone on the target skeleton part of the source skeleton as well? Only add bones that are present on the target.
			if (SourceSkeletonBoneIndex != INDEX_NONE)
			{
				// TODO: Do we need to do this at runtime? This might fail if the LOD level of the source and the target differ. We either move this to the runtime pose remapping or store a matrix of remappings.
				const FBoneIndexType RemappedIndex = SourceSkeletonIndexToPoseIndex[SourceSkeletonBoneIndex];

				// There are cases where the given bone are present in the skeleton, but not part of the actual pose/skeletal mesh,
				// like e.g. when they are disabled for the given LOD on the target while they are not on the source. Skip these bones.
				if (RemappedIndex != INDEX_NONE && RemappedIndex < SourceNumBonesInLOD)
				{
					FRemappedBone RemappedBone;
					RemappedBone.SourceBoneIndex = RemappedIndex;
					RemappedBone.TargetBoneIndex = BoneIndex;

					SourceToTargetBoneIndexMapPerLOD[LODLevel].BoneIndexMap.Add(RemappedBone);
				}
			}
		}
	}
}

// TODO: Source pose dictates the LOD level of the target at the moment. What if the LOD levels of source and target are not in sync? We probably need to use the target skel mesh component LOD level when preparing the target pose.
void FRemapPoseData::RemapPose(const UE::AnimNext::FLODPoseHeap& SourcePose,
	UE::AnimNext::FLODPoseHeap& OutTargetPose) const
{
	SCOPE_CYCLE_COUNTER(STAT_AnimNext_RemapPose_Mesh2Mesh);

	const int32 SourceLODLevel = SourcePose.LODLevel;

	const bool IsAdditive = false;
	if (OutTargetPose.ShouldPrepareForLOD(*TargetRefPose, SourceLODLevel, SourcePose.IsAdditive()))
	{
		OutTargetPose.PrepareForLOD(*TargetRefPose, SourceLODLevel, /*bSetRefPose=*/true, IsAdditive);
	}

	OutTargetPose.Flags = SourcePose.Flags;

	const TArray<FRemappedBone>& SourceToTargetBoneIndexMap = SourceToTargetBoneIndexMapPerLOD[SourceLODLevel].BoneIndexMap;
	for (int32 MappingElementIndex = 0; MappingElementIndex < SourceToTargetBoneIndexMap.Num(); ++MappingElementIndex)
	{
		const int32 SourceBoneIndex = SourceToTargetBoneIndexMap[MappingElementIndex].SourceBoneIndex;
		const int32 TargetBoneIndex = SourceToTargetBoneIndexMap[MappingElementIndex].TargetBoneIndex;

		const auto& TargetTransform = SourcePose.LocalTransformsView[SourceBoneIndex];
		OutTargetPose.LocalTransforms[TargetBoneIndex] = TargetTransform;
	}
}

void FRemapPoseData::RemapAttributes(const UE::AnimNext::FLODPose& SourceLODPose,
	const UE::Anim::FHeapAttributeContainer& InAttributes,
	const UE::AnimNext::FLODPose& TargetLODPose,
	UE::Anim::FHeapAttributeContainer& OutAttributes)
{
	const USkeletalMesh* SourceSkeletalMesh = SourceRefPose->SkeletalMesh.Get();
	const FReferenceSkeleton& SourceRefSkeleton = SourceSkeletalMesh->GetRefSkeleton();
	const TArrayView<const FBoneIndexType> SourceLODBoneIndexToSkeletonBoneIndexMap = SourceLODPose.GetLODBoneIndexToSkeletonBoneIndexMap();

	const USkeletalMesh* TargetSkeletalMesh = TargetRefPose->SkeletalMesh.Get();
	const FReferenceSkeleton& TargetRefSkeleton = TargetSkeletalMesh->GetRefSkeleton();
	const TArrayView<const FBoneIndexType> TargetSkeletonBoneToLODBoneIndexMap = TargetLODPose.GetSkeletonBoneIndexToLODBoneIndexMap();

	for (const TWeakObjectPtr<UScriptStruct> WeakScriptStruct : InAttributes.GetUniqueTypes())
	{
		const UScriptStruct* ScriptStruct = WeakScriptStruct.Get();
		const int32 TypeIndex = InAttributes.FindTypeIndex(ScriptStruct);
		if (TypeIndex != INDEX_NONE)
		{
			const TArray<UE::Anim::TWrappedAttribute<FDefaultAllocator>, FDefaultAllocator>& SourceValues = InAttributes.GetValues(TypeIndex);
			const TArray<UE::Anim::FAttributeId, FDefaultAllocator>& AttributeIds = InAttributes.GetKeys(TypeIndex);

			// Try and remap all the source attributes to their respective new bone indices
			for (int32 EntryIndex = 0; EntryIndex < AttributeIds.Num(); ++EntryIndex)
			{
				const UE::Anim::FAttributeId& AttributeId = AttributeIds[EntryIndex];

				// Remap the source bone from LOD pose bone index to a skeleton bone index and get the bone name.
				const int32 SourceLODBoneIndex = AttributeId.GetIndex();
				const int32 SourceSkeletonBoneIndex = SourceLODBoneIndexToSkeletonBoneIndexMap[SourceLODBoneIndex];
				const FName BoneName = SourceRefSkeleton.GetBoneName(SourceSkeletonBoneIndex);
				
				// Find the given bone inside the target skeleton, if it is in there, remap the attribute.
				const int32 TargetSkeletonBoneIndex = TargetRefSkeleton.FindBoneIndex(BoneName);
				if (TargetSkeletonBoneIndex != INDEX_NONE)
				{
					const int32 TargetLODBoneIndex = TargetSkeletonBoneToLODBoneIndexMap[TargetSkeletonBoneIndex];

					const UE::Anim::FAttributeId NewInfo(AttributeId.GetName(), TargetLODBoneIndex, AttributeId.GetNamespace());
					uint8* NewAttribute = OutAttributes.FindOrAdd(ScriptStruct, NewInfo);
					ScriptStruct->CopyScriptStruct(NewAttribute, SourceValues[EntryIndex].GetPtr<void>());
				}
			}
		}
	}
}