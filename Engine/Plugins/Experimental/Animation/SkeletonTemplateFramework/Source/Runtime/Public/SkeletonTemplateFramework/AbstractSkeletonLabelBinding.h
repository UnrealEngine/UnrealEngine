// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AbstractSkeletonLabelBinding.generated.h"

class UAbstractSkeletonLabelCollection;
class USkeleton;

USTRUCT()
struct FAbstractSkeleton_LabelBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FName Label;

	UPROPERTY()
	FName BoneName;

	UPROPERTY()
	TObjectPtr<const UAbstractSkeletonLabelCollection> SourceCollection;
};

UCLASS(MinimalAPI, BlueprintType)
class UAbstractSkeletonLabelBinding : public UObject
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool BindBoneToLabel(const TObjectPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName BoneName, const FName Label);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool UnbindBoneFromLabel(const TObjectPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName BoneName, const FName Label);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool AddLabelCollection(const TObjectPtr<const UAbstractSkeletonLabelCollection> InCollection);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool RemoveLabelCollection(const TObjectPtr<const UAbstractSkeletonLabelCollection> InCollection);
	
	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool SetSkeleton(const TObjectPtr<USkeleton> InSkeleton);

#endif // WITH_EDITOR

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool IsLabelBound(const TObjectPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName LabelName) const;

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API FName GetLabelBinding(const TObjectPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName LabelName) const;

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API TConstArrayView<FAbstractSkeleton_LabelBinding> GetLabelBindings() const;
	
	SKELETONTEMPLATEFRAMEWORKRUNTIME_API TObjectPtr<USkeleton> GetSkeleton() const;

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API TConstArrayView<TObjectPtr<const UAbstractSkeletonLabelCollection>> GetLabelCollections() const;

private:
	UPROPERTY()
	TArray<TObjectPtr<const UAbstractSkeletonLabelCollection>> LabelCollections;

	UPROPERTY(AssetRegistrySearchable)
	TObjectPtr<USkeleton> Skeleton;

	UPROPERTY()
	TArray<FAbstractSkeleton_LabelBinding> LabelBindings;
};