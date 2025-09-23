// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanOutfitEditorPipeline.generated.h"

class USkeletalMesh;

USTRUCT()
struct FMetaHumanOutfitPipelineBuildInput
{
	GENERATED_BODY()

public:
};

UCLASS(EditInlineNew)
class METAHUMANDEFAULTEDITORPIPELINE_API UMetaHumanOutfitEditorPipeline : public UMetaHumanItemEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanOutfitEditorPipeline();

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

	/**
	 * If this clothing covers any part of the head mesh, you may want to provide a hidden face map
	 * to remove or shrink the head geometry out of the way of the clothing. 
	 * 
	 * This helps to prevent the head and clothing geometry from intersecting, especially at lower
	 * LODs where the geometry is coarser.
	 * 
	 * The skin mesh sections will sample in their UV space from this map to determine if they 
	 * should be removed, shrunk or left unmodified. Shrinking is useful for geometry near the 
	 * edges of the clothing that is partly visible.
	 * 
	 * For legacy reasons, all channels in the map are sampled and the greatest value is used.
	 * 
	 * The values in the map will be interpreted as follows, where 0 is black and 1 is white:
	 * 
	 * - A value of 0.1 or less (i.e. close to black) will cause the geometry to be removed.
	 * 
	 * - A value of 0.8 or more (i.e. close to white) will cause the geometry to be left unmodified.
	 * 
	 * - Values in between will cause the geometry to be shrunk up to 2.5 units from its original 
	 *   position. The lower (i.e. darker) the value, the more it will be shrunk.
	 * 
	 * Note that this map is currently not applied in preview. You must assemble the MetaHuman to
	 * see the results.
	 */
	UPROPERTY(EditAnywhere, Category = "Outfit")
	TObjectPtr<UTexture2D> HeadHiddenFaceMap;

	/**
	 * This hidden face map works in the same way as the HeadHiddenFaceMap, except it's applied to
	 * the body mesh.
	 * 
	 * This map is applied in preview, but it only removes geometry there, it doesn't shrink the 
	 * geometry. You must assemble the MetaHuman to see the results of shrinking.
	 */
	UPROPERTY(EditAnywhere, Category = "Outfit")
	TObjectPtr<UTexture2D> BodyHiddenFaceMap;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
