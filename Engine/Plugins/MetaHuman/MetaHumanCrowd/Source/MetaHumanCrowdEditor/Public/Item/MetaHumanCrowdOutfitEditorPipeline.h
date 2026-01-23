// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanCrowdOutfitEditorPipeline.generated.h"

class UDataflow;
class UMetaHumanCharacter;
class USkeletalMesh;

USTRUCT()
struct FMetaHumanCrowdOutfitFitTarget
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TSoftObjectPtr<UMetaHumanCharacter> BodyCharacter;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> MergedHeadAndBodyMesh;
};

USTRUCT()
struct FMetaHumanCrowdOutfitBuildInput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget> FitTargets;
};

UCLASS(EditInlineNew)
class UMetaHumanCrowdOutfitEditorPipeline : public UMetaHumanItemEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdOutfitEditorPipeline();

	virtual void BuildItem(
		const FMetaHumanPaletteItemPath& ItemPath,
		TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
		const FInstancedStruct& BuildInput,
		TArrayView<const FMetaHumanPinnedSlotSelection> SortedPinnedSlotSelections,
		TArrayView<const FMetaHumanPaletteItemPath> SortedItemsToExclude,
		FMetaHumanPaletteBuildCacheEntry& BuildCache,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		TNotNull<UObject*> OuterForGeneratedObjects,
		const FOnBuildComplete& OnComplete) const override;

	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;
	
	UPROPERTY(EditAnywhere, Category = "Outfit")
	TObjectPtr<UDataflow> OutfitResizeDataflowAsset;

	UPROPERTY(EditAnywhere, Category = "Outfit")
	TArray<TSoftObjectPtr<UMetaHumanCharacter>> CompatibleBodies;
	
private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
