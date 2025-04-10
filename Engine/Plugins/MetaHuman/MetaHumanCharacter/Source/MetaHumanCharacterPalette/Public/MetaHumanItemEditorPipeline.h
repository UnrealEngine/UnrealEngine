// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterEditorPipeline.h"

#include "Misc/NotNull.h"

#include "MetaHumanItemEditorPipeline.generated.h"

struct FInstancedStruct;
struct FMetaHumanPaletteBuildCacheEntry;
class UMetaHumanItemPipeline;

/**
 * The editor-only component of a UMetaHumanItemPipeline.
 */
UCLASS(Abstract, MinimalAPI)
class UMetaHumanItemEditorPipeline : public UMetaHumanCharacterEditorPipeline
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	DECLARE_DELEGATE_OneParam(FOnBuildComplete, FInstancedStruct&& /* BuildOutput */);

	/**
	 * Builds the item based on input from the hosting Collection pipeline. 
	 * 
	 * For example, the build input could be a body mesh that this item pipeline should fit 
	 * clothing to.
	 * 
	 * Can only be called from a Collection or Item pipeline. Items can't be built by themselves,
	 * they need to be hosted by a Collection.
	 */
	virtual void BuildItem(
		TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
		const FInstancedStruct& BuildInput,
		FMetaHumanPaletteBuildCacheEntry& BuildCache,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		TNotNull<UObject*> OuterForGeneratedObjects,
		const FOnBuildComplete& OnComplete) const
		PURE_VIRTUAL(UMetaHumanItemEditorPipeline::BuildItem,);

	METAHUMANCHARACTERPALETTE_API virtual void BuildItemSynchronous(
		TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
		const FInstancedStruct& BuildInput,
		FMetaHumanPaletteBuildCacheEntry& BuildCache,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		TNotNull<UObject*> OuterForGeneratedObjects,
		FInstancedStruct& OutBuildOutput) const;

	/** Returns the runtime pipeline instance corresponding to this editor pipeline instance. */
	METAHUMANCHARACTERPALETTE_API virtual TNotNull<const UMetaHumanItemPipeline*> GetRuntimePipeline() const;

	/** Calls GetRuntimePipeline. No need for subclasses to implement this. */
	METAHUMANCHARACTERPALETTE_API virtual TNotNull<const UMetaHumanCharacterPipeline*> GetRuntimeCharacterPipeline() const override;
#endif // WITH_EDITOR
};
