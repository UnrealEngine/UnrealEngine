// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HierarchyTable.h"
#include "HierarchyTableBlendProfile.h"

#include "BlendProfileStandalone.generated.h"

UENUM()
enum class EBlendProfileStandaloneType
{
	WeightFactor,
	TimeFactor,
	BlendMask
};

UCLASS(EditInlineNew, BlueprintType)
class HIERARCHYTABLEANIMATIONRUNTIME_API UBlendProfileStandalone : public UObject
{
	GENERATED_BODY()

public:
	// Begin UObject
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
#endif
	// End UObject

#if WITH_EDITOR
	void UpdateHierarchy();

	void UpdateCachedData();
#endif

	TObjectPtr<USkeleton> GetSkeleton() const;

public:
	UPROPERTY(VisibleAnywhere, Category=Default, AssetRegistrySearchable)
	EBlendProfileStandaloneType Type;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UHierarchyTable> Table;
#endif // WITH_EDITORONLY_DATA

	// The flattened version of the table data for use at runtime instead of,
	// slowly traversing the table tree.
	UPROPERTY()
	FBlendProfileStandaloneCachedData CachedBlendProfileData;

	UPROPERTY(VisibleAnywhere, Category=Default)
	TObjectPtr<USkeleton> Skeleton;

private:
	UPROPERTY()
	FGuid SkeletonHierarchyGuid;

	UPROPERTY()
	FGuid SkeletonVirtualBonesHierarchyGuid;

};

