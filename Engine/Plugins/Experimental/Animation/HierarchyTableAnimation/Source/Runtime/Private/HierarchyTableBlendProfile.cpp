// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableBlendProfile.h"

#include "SkeletonHierarchyTableType.h"
#include "HierarchyTableDefaultTypes.h"
#include "MaskProfile/HierarchyTableTypeMask.h"

FHierarchyTableBlendProfile::FHierarchyTableBlendProfile(TObjectPtr<UHierarchyTable> InHierarchyTable)
{
	const FHierarchyTable_TableType_Skeleton& TableMetadata = InHierarchyTable->GetTableMetadata<FHierarchyTable_TableType_Skeleton>();
	Skeleton = TableMetadata.Skeleton;

	const FReferenceSkeleton RefSkeleton = Skeleton->GetReferenceSkeleton();

	const int32 BoneCount = RefSkeleton.GetNum();
	BoneBlendWeights.Reserve(BoneCount);

	if (InHierarchyTable->IsElementType<FHierarchyTable_ElementType_Float>())
	{
		for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
		{
			if (const FHierarchyTableEntryData* EntryData = InHierarchyTable->GetTableEntry(BoneIndex))
			{
				BoneBlendWeights.Add(EntryData->GetValue<FHierarchyTable_ElementType_Float>()->Value);
			}
			else
			{
				BoneBlendWeights.Add(0.0f);
			}
		}
	}
	else if (InHierarchyTable->IsElementType<FHierarchyTable_ElementType_Mask>())
	{
		for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
		{
			if (const FHierarchyTableEntryData* EntryData = InHierarchyTable->GetTableEntry(BoneIndex))
			{
				BoneBlendWeights.Add(EntryData->GetValue<FHierarchyTable_ElementType_Mask>()->Value);
			}
			else
			{
				BoneBlendWeights.Add(0.0f);
			}
		}
	}
	else
	{
		ensureMsgf(false, TEXT("Unsupported hierarchy table type, use Float or Mask element type instead"));
		for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
		{
			BoneBlendWeights.Add(1.0f);
		}
	}
}

float FHierarchyTableBlendProfile::GetBoneBlendScale(int32 InBoneIdx) const
{
	return BoneBlendWeights[InBoneIdx];
}

int32 FHierarchyTableBlendProfile::GetNumBlendEntries() const
{
	return BoneBlendWeights.Num();
}

int32 FHierarchyTableBlendProfile::GetPerBoneInterpolationIndex(const FCompactPoseBoneIndex& InCompactPoseBoneIndex, const FBoneContainer& BoneContainer, const IInterpolationIndexProvider::FPerBoneInterpolationData* Data) const
{
	return InCompactPoseBoneIndex.GetInt();
}

int32 FHierarchyTableBlendProfile::GetPerBoneInterpolationIndex(const FSkeletonPoseBoneIndex InSkeletonBoneIndex, const USkeleton* TargetSkeleton, const IInterpolationIndexProvider::FPerBoneInterpolationData* Data) const
{
	return InSkeletonBoneIndex.GetInt();
}

TObjectPtr<USkeleton> FHierarchyTableBlendProfile::GetSkeleton() const
{
	return Skeleton;
}