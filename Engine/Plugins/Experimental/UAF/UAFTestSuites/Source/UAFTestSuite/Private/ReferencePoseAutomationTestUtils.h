// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/Package.h"

namespace UE::UAF::Tests::ReferencePoseTestUtils
{
	// Creates a transient skeletal mesh with a chain of bones and a single LOD that requires every bone.
	// With bParentToRoot, every bone after the first is a child of the first bone.
	inline USkeletalMesh* CreateSkeletalMesh(TConstArrayView<FName> BoneNames, bool bParentToRoot = false)
	{
		USkeletalMesh* SkeletalMesh = NewObject<USkeletalMesh>(GetTransientPackage());

		{
			FReferenceSkeletonModifier RefSkeletonModifier(SkeletalMesh->GetRefSkeleton(), nullptr);
			for (int32 BoneIndex = 0; BoneIndex < BoneNames.Num(); ++BoneIndex)
			{
				const int32 ParentIndex = (bParentToRoot && BoneIndex > 0) ? 0 : BoneIndex - 1;
				RefSkeletonModifier.Add(FMeshBoneInfo(BoneNames[BoneIndex], BoneNames[BoneIndex].ToString(), ParentIndex), FTransform::Identity);
			}
		}

		FSkeletalMeshLODRenderData* LODRenderData = new FSkeletalMeshLODRenderData();
		for (int32 BoneIndex = 0; BoneIndex < BoneNames.Num(); ++BoneIndex)
		{
			LODRenderData->RequiredBones.Add(static_cast<FBoneIndexType>(BoneIndex));
		}

		SkeletalMesh->AllocateResourceForRendering();
		SkeletalMesh->GetResourceForRendering()->LODRenderData.Add(LODRenderData);

		// FRemapPoseData reads the LOD count from the LOD info, not from the render data.
		SkeletalMesh->AddLODInfo();

		return SkeletalMesh;
	}
}
