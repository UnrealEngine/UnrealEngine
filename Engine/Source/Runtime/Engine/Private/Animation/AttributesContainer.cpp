// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AttributesContainer.h"
#include "BoneContainer.h"

namespace UE::Anim
{
	const FName BoneAttributeNamespace{"bone"};

	namespace Conversion
	{
		template<>
		FMeshPoseBoneIndex MakeIndex(FCompactPoseBoneIndex BoneIndex, const FBoneContainer& BoneContainer)
		{
			// Guard against invalid compact-pose indexing
			const bool bValidBoneIndex = BoneContainer.GetBoneIndicesArray().IsValidIndex(BoneIndex.GetInt());
			return bValidBoneIndex ? BoneContainer.MakeMeshPoseIndex(BoneIndex) : FMeshPoseBoneIndex(INDEX_NONE);
		}

		template<>
		FCompactPoseBoneIndex MakeIndex(FMeshPoseBoneIndex BoneIndex, const FBoneContainer& BoneContainer)
		{
			return BoneContainer.MakeCompactPoseIndex(BoneIndex);
		}
	}
}
