// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/BlendProfile.h"
#include "HierarchyTable.h"

class HIERARCHYTABLEANIMATIONRUNTIME_API FHierarchyTableBlendProfile : public IBlendProfileInterface
{
public:
	FHierarchyTableBlendProfile() = default;
	virtual ~FHierarchyTableBlendProfile() = default;

	FHierarchyTableBlendProfile(TObjectPtr<UHierarchyTable> InHierarchyTable, const EBlendProfileMode InMode);

	FHierarchyTableBlendProfile(const TObjectPtr<USkeleton> InSkeleton, const EBlendProfileMode InMode);

	// IBlendProfileInterface
	virtual float GetBoneBlendScale(int32 InBoneIdx) const override;
	virtual int32 GetNumBlendEntries() const override;
	virtual int32 GetPerBoneInterpolationIndex(const FCompactPoseBoneIndex& InCompactPoseBoneIndex, const FBoneContainer& BoneContainer, const IInterpolationIndexProvider::FPerBoneInterpolationData* Data) const override;
	virtual int32 GetPerBoneInterpolationIndex(const FSkeletonPoseBoneIndex InSkeletonBoneIndex, const USkeleton* TargetSkeleton, const IInterpolationIndexProvider::FPerBoneInterpolationData* Data) const override;
	virtual EBlendProfileMode GetMode() const override;
	virtual TObjectPtr<USkeleton> GetSkeleton() const override;

	struct FNamedFloat
	{
		FName Name;
		float Value;

		FNamedFloat(const FName InName, const float InValue)
			: Name(InName)
			, Value(InValue)
		{
		}
	};

	const UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement>& GetCurveBlendWeights() const;
	const TArray<FNamedFloat>& GetAttributeBlendWeights() const;

	void ConstructBlendProfile(const TObjectPtr<UBlendProfile> OutBlendProfile) const;

	bool IsValidBoneIndex(const int32 BoneIndex) const;

private:
	TObjectPtr<USkeleton> Skeleton;

	TArray<float> BoneBlendWeights;

	UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement> CurveBlendWeights;

	TArray<FNamedFloat> AttributeBlendWeights;

	EBlendProfileMode Mode = EBlendProfileMode::WeightFactor;
};