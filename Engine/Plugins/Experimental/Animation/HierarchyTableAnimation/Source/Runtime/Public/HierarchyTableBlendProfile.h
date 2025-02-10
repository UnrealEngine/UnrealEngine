// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/BlendProfile.h"
#include "HierarchyTable.h"

class HIERARCHYTABLEANIMATIONRUNTIME_API FHierarchyTableBlendProfile : public IBlendProfileInterface
{
public:
	FHierarchyTableBlendProfile() = default;
	virtual ~FHierarchyTableBlendProfile() = default;

	FHierarchyTableBlendProfile(TObjectPtr<UHierarchyTable> InHierarchyTable);

	// IBlendProfileInterface
	virtual float GetBoneBlendScale(int32 InBoneIdx) const override;
	virtual int32 GetNumBlendEntries() const override;
	virtual int32 GetPerBoneInterpolationIndex(const FCompactPoseBoneIndex& InCompactPoseBoneIndex, const FBoneContainer& BoneContainer, const IInterpolationIndexProvider::FPerBoneInterpolationData* Data) const override;
	virtual int32 GetPerBoneInterpolationIndex(const FSkeletonPoseBoneIndex InSkeletonBoneIndex, const USkeleton* TargetSkeleton, const IInterpolationIndexProvider::FPerBoneInterpolationData* Data) const override;
	virtual TObjectPtr<USkeleton> GetSkeleton() const override;

private:
	TObjectPtr<USkeleton> Skeleton;

	TArray<float> BoneBlendWeights;
};