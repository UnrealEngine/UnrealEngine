// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AttributesContainer.h"
#include "Animation/BlendProfile.h"
#include "HierarchyTable.h"

#include "HierarchyTableBlendProfile.generated.h"

USTRUCT()
struct FMaskedAttributeWeightSerialised
{
	GENERATED_BODY()

	UPROPERTY()
	FName AttributeNamespace;
	
	UPROPERTY()
	FName AttributeName;
	
	UPROPERTY()
	int32 AttributeIndex;

	UPROPERTY()
	float Weight;
};

USTRUCT()
struct FMaskedCurveWeightSerialised
{
	GENERATED_BODY()

	UPROPERTY()
	FName CurveName;

	UPROPERTY()
	float Weight;
};

USTRUCT()
struct HIERARCHYTABLEANIMATIONRUNTIME_API FBlendProfileStandaloneCachedData
{
	GENERATED_BODY()

public:
	void UnpackCachedData();

	void Init(TObjectPtr<UHierarchyTable> InHierarchyTable, const EBlendProfileMode InMode);

	void Reset();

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

	struct FMaskedAttributeWeight
	{
		UE::Anim::FAttributeId Attribute;
		float Weight;

		FMaskedAttributeWeight(const UE::Anim::FAttributeId InAttribute, const float InWeight)
			: Attribute(InAttribute)
			, Weight(InWeight)
		{
		}
	};

	const TArray<float>& GetBoneBlendWeights() const;

	const UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement>& GetCurveBlendWeights() const;

	const TArray<FMaskedAttributeWeight>& GetAttributeBlendWeights() const;

	void ConstructBlendProfile(const TObjectPtr<UBlendProfile> OutBlendProfile) const;

	bool IsValidBoneIndex(const int32 BoneIndex) const;
	
	TObjectPtr<USkeleton> GetSkeleton() const;

private:
	UPROPERTY()
	TObjectPtr<USkeleton> Skeleton;

	UPROPERTY()
	TArray<float> BoneBlendWeights;

	UPROPERTY()
	TArray<FMaskedCurveWeightSerialised> SerializedCurveBlendWeights;

	UPROPERTY()
	TArray<FMaskedAttributeWeightSerialised> SerializedAttributeBlendWeights;

	UPROPERTY()
	EBlendProfileMode Mode = EBlendProfileMode::WeightFactor;

private:
	UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement> CurveBlendWeights;

	TArray<FMaskedAttributeWeight> AttributeBlendWeights;
};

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

	struct FMaskedAttributeWeight
	{
		UE::Anim::FAttributeId Attribute;
		float Weight;

		FMaskedAttributeWeight(const UE::Anim::FAttributeId InAttribute, const float InWeight)
			: Attribute(InAttribute)
			, Weight(InWeight)
		{
		}
	};

	const UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement>& GetCurveBlendWeights() const;
	const TArray<FMaskedAttributeWeight>& GetAttributeBlendWeights() const;

	void ConstructBlendProfile(const TObjectPtr<UBlendProfile> OutBlendProfile) const;

	bool IsValidBoneIndex(const int32 BoneIndex) const;

private:
	TObjectPtr<USkeleton> Skeleton;

	TArray<float> BoneBlendWeights;

	UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement> CurveBlendWeights;

	TArray<FMaskedAttributeWeight> AttributeBlendWeights;

	EBlendProfileMode Mode = EBlendProfileMode::WeightFactor;
};