// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCollectionEditorPipeline.h"

#include "MetaHumanCollectionPipeline.h"

#if WITH_EDITOR

void UMetaHumanCollectionEditorPipeline::BuildCollection(
	TNotNull<const UMetaHumanCollection*> Collection,
	TNotNull<UObject*> OuterForGeneratedAssets,
	const TArray<FMetaHumanPinnedSlotSelection>& SortedPinnedSlotSelections,
	const TArray<FMetaHumanPaletteItemPath>& SortedItemsToExclude,
	const FInstancedStruct& BuildInput,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete) const
{
	const FBuildCollectionParams Params
	{
		.Collection = Collection,
		.OuterForGeneratedAssets = OuterForGeneratedAssets,
		.SortedPinnedSlotSelections = MakeConstArrayView(SortedPinnedSlotSelections),
		.SortedItemsToExclude = MakeConstArrayView(SortedItemsToExclude),
		.BuildInput = BuildInput
	};

	BuildCollection(Params, OnComplete);
}

bool UMetaHumanCollectionEditorPipeline::BeginCharacterEditorAssemble(TNotNull<UMetaHumanCollection*> InCollection, const FString& InCharacterName)
{
	return true;
}

void UMetaHumanCollectionEditorPipeline::EndCharacterEditorAssemble(TNotNull<UMetaHumanCollection*> InCollection)
{
}

TNotNull<const UMetaHumanCollectionPipeline*> UMetaHumanCollectionEditorPipeline::GetRuntimePipeline() const
{
	// The editor pipeline is assumed to be a direct subobject of the runtime pipeline.
	//
	// Pipelines with a different setup can override this function.

	return CastChecked<UMetaHumanCollectionPipeline>(GetOuter());
}

TNotNull<const UMetaHumanCharacterPipeline*> UMetaHumanCollectionEditorPipeline::GetRuntimeCharacterPipeline() const
{
	return CastChecked<UMetaHumanCharacterPipeline>(GetRuntimePipeline());
}

UBlueprint* UMetaHumanCollectionEditorPipeline::WriteActorBlueprint(const FString& InBlueprintPath) const
{
	FWriteBlueprintSettings Settings;
	Settings.BlueprintPath = InBlueprintPath;
	return WriteActorBlueprint(Settings);
}

UBlueprint* UMetaHumanCollectionEditorPipeline::WriteActorBlueprint(const FWriteBlueprintSettings& InWriteBlueprintSettings) const
{
	return nullptr;
}

bool UMetaHumanCollectionEditorPipeline::UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const
{
	return false;
}

#endif // WITH_EDITOR