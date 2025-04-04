// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionEditorPipeline.h"

#include "TextureGraph.h"

#include "MetaHumanDefaultEditorPipelineDCC.generated.h"


USTRUCT()
struct FMetaHumanExportDCCSettings
{
	GENERATED_BODY()

	// Directory to place the generated archive
	UPROPERTY(EditAnywhere, Category = "Output", DisplayName = "Output Directory")
	FDirectoryPath OutputDir;
};

/**
 * Information about the exported MetaHuman.
 */
USTRUCT()
struct FMetaHumanExportDCCManifest
{
	GENERATED_BODY()

	UPROPERTY()
	FString MetaHumanName;

	UPROPERTY()
	FString ExportPluginVersion;

	UPROPERTY()
	FString ExportEngineVersion;

	UPROPERTY()
	FDateTime ExportedAt;
};

/**
 * Editor pipeline for UMetaHumanDefaultPipelineDCC
 */
UCLASS(EditInlineNew)
class METAHUMANDEFAULTEDITORPIPELINE_API UMetaHumanDefaultEditorPipelineDCC : public UMetaHumanCollectionEditorPipeline
{
	GENERATED_BODY()

public:

	//~Begin UMetaHumanCollectionEditorPipeline interface
	virtual void BuildCollection(
		TNotNull<const UMetaHumanCollection*> Collection,
		TNotNull<UObject*> OuterForGeneratedAssets,
		const TArray<FMetaHumanPaletteItemPath>& ItemsToExclude,
		const FInstancedStruct& BuildInput,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		const FOnBuildComplete& OnComplete) const;

	virtual void UnpackCharacterPaletteAssets(
		UMetaHumanCollection* CharacterPalette,
		const FOnUnpackComplete& OnComplete) const override;

	virtual bool ShouldGenerateCollectionAndInstanceAssets() const override
	{
		return false;
	}

	virtual TSubclassOf<AActor> GetEditorActorClass() const
	{
		return nullptr;
	}

	virtual UBlueprint* WriteActorBlueprint(const FString& InBlueprintPath) const override 
	{
		return nullptr;
	}
	
	virtual bool UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const override 
	{
		return false;
	}

	virtual TSharedRef<FMetaHumanCharacterPaletteItem> MakePartFromAsset(FName SlotName, const FAssetData& Asset, UObject* OuterForWardrobeItem) const override;
	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;
	//~End UMetaHumanCollectionEditorPipeline interface

	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TObjectPtr<UTextureGraphInstance> BodyTextureGraph;

private:

	bool BakeBodyColorToImage(
		TNotNull<const class UMetaHumanCharacter*> Character,
		const FString& TempAssetFolderPath,
		const FString& CharacterName, 
		FImage& BodyColorImage) const;
};
