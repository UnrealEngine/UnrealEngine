// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterEditorPipelineSpecification.h"
#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipeline.h"

#include "Misc/NotNull.h"
#include "UObject/Object.h"

#include "MetaHumanCharacterEditorPipeline.generated.h"

enum class EMetaHumanCharacterPaletteBuildQuality : uint8;
struct FMetaHumanCharacterPaletteItem;
class ITargetPlatform;
class UBlueprint;
class UMetaHumanCharacterInstance;
class UMetaHumanCharacterPipelineSpecification;
class UMetaHumanCollection;
class UMetaHumanWardrobeItem;

UENUM()
enum class EMetaHumanBuildStatus : uint8
{
	Succeeded,
	Failed
};

/**
 * The editor-only component of a UMetaHumanCharacterPipeline.
 */
UCLASS(Abstract, MinimalAPI, NotBlueprintable, EditInlineNew)
class UMetaHumanCharacterEditorPipeline : public UObject
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	DECLARE_DELEGATE_OneParam(FOnUnpackComplete, EMetaHumanBuildStatus /* Status */);

	/** Get the corresponding runtime pipeline */
	virtual TNotNull<const UMetaHumanCharacterPipeline*> GetRuntimeCharacterPipeline() const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::GetRuntimeCharacterPipeline, return NewObject<UMetaHumanCharacterPipeline>(););

	/**
	 * IMPORTANT: Don't call this directly. Call UnpackAssets on the Collection.
	 * 
	 * Builds the Collection if necessary and then moves any internal assets such as meshes and 
	 * textures out to their own packages, so that they are visible in the Content Browser.
	 * 
	 * These assets will still be referenced from the Collection's built data.
	 */
	virtual void UnpackCharacterPaletteAssets(
		UMetaHumanCollection* Collection,
		const FOnUnpackComplete& OnComplete) const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::UnpackCharacterPaletteAssets,);

	/** Returns true if an asset of the given class can be added to the given slot on a palette. */
	METAHUMANCHARACTERPALETTE_API bool IsPrincipalAssetClassCompatibleWithSlot(FName SlotName, TNotNull<const UClass*> AssetClass) const;
	
	/** Returns true if the given Wardrobe Item can be added to the given slot on a palette. */
	METAHUMANCHARACTERPALETTE_API bool IsWardrobeItemCompatibleWithSlot(FName SlotName, TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem) const;
		
	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::GetSpecification, return NewObject<UMetaHumanCharacterEditorPipelineSpecification>(););
#endif // WITH_EDITOR
};
