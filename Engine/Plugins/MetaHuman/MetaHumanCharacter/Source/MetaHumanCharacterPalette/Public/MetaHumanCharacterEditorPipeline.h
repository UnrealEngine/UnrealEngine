// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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
class UMetaHumanCharacterPalette;
class UMetaHumanCharacterPipelineSpecification;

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
	DECLARE_DELEGATE_OneParam(FOnBuildComplete, EMetaHumanBuildStatus /* Status */);
	DECLARE_DELEGATE_OneParam(FOnUnpackComplete, EMetaHumanBuildStatus /* Status */);

	/** Returns the runtime pipeline instance corresponding to this editor pipeline instance. */
	METAHUMANCHARACTERPALETTE_API virtual TNotNull<const UMetaHumanCharacterPipeline*> GetRuntimePipeline() const;

	/**
	 * Produces opaque data that's stored on the Character Palette for a target platform.
	 *
	 * Should be called when any parts or build-time parameters have changed, before assembling a 
	 * new instance.
	 *
	 * Does platform-specific actions, so should be called if the preview platform changes.
	 *
	 * Should NOT read the current value of any scalability vars, as the editor's scalability 
	 * settings should not affect build, only assembly. However, it may do things like determine 
	 * the range of a scalability var for the target platform.
	 */
	virtual void BuildCharacterPaletteForPlatform(
		UMetaHumanCharacterPalette* CharacterPalette,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		const FOnBuildComplete& OnComplete) const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::BuildCharacterPaletteForPlatform,);

	/**
	 * IMPORTANT: Don't call this directly. Call UnpackAssets on the Character Palette.
	 * 
	 * Builds the Palette if necessary and then moves any internal assets such as meshes and 
	 * textures out to their own packages, so that they are visible in the Content Browser.
	 * 
	 * These assets will still be referenced from the Palette's built data.
	 */
	virtual void UnpackCharacterPaletteAssets(
		UMetaHumanCharacterPalette* CharacterPalette,
		const FOnUnpackComplete& OnComplete) const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::UnpackCharacterPaletteAssets,);

	METAHUMANCHARACTERPALETTE_API virtual bool CanMakePartFromAsset(FName SlotName, const FAssetData& Asset) const;
		
	/** 
	 * Makes a character part from the given asset.
	 * 
	 * Guaranteed to succeed if CanMakePartFromAsset returns true for the same asset.
	 */
	virtual TSharedRef<FMetaHumanCharacterPaletteItem> MakePartFromAsset(FName SlotName, const FAssetData& Asset) const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::MakePartFromAsset, return MakeShared<FMetaHumanCharacterPaletteItem>(););

	/**
	 * Returns an actor class that supports Character Instances targeting this pipeline.
	 * 
	 * This actor type will be used in the Character editor viewport.
	 *
	 * The returned class must implement IMetaHumanCharacterEditorActorInterface.
	 *
	 * If this returns null, it will be treated as an error but callers will handle it gracefully.
	 * Pipelines that don't have their own editor actor class can return AMetaHumanCharacterEditorActor::StaticClass().
	 */
	virtual TSubclassOf<AActor> GetEditorActorClass() const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::GetEditorActorClass, return nullptr;);

	/**
	 * Returns whether the pipeline should generate Palette and Instance assets.
	 */
	virtual bool ShouldGeneratePaletteAndInstanceAssets() const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::ShouldGeneratePaletteAndInstanceAssets, return true;);

	/**
	 * Generates a blueprint actor asset on the given path.
	 * 
	 * Resulting blueprint should be an asset based on or a duplicate of the GetActorClass(), but this is
	 * implementation dependent.
	 */
	virtual UBlueprint* WriteActorBlueprint(
		const FString& InBlueprintPath) const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::WriteActorBlueprint, return nullptr;);
	
	/**
	 * Updates the the given blueprint asset with the given character instance.
	 * 
	 * In the implementation, user can add components to the blueprint or reconfigure
	 * it depending on the parameters (e.g. legacy, export quality etc.).
	 */
	virtual bool UpdateActorBlueprint(
		const UMetaHumanCharacterInstance* InCharacterInstance,
		UBlueprint* InBlueprint) const
		PURE_VIRTUAL(UMetaHumanCharacterEditorPipeline::UpdateActorBlueprint, return false;);
#endif // WITH_EDITOR
};
