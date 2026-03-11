// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanCharacterPalette.h"
#include "MetaHumanItemPipeline.h"

#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"

#if WITH_EDITOR

void UMetaHumanItemEditorPipeline::BuildItem(
	const FMetaHumanPaletteItemPath& ItemPath,
	TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
	const FInstancedStruct& BuildInput,
	TConstArrayView<FMetaHumanPinnedSlotSelection> SortedPinnedSlotSelections,
	TConstArrayView<FMetaHumanPaletteItemPath> SortedItemsToExclude,
	FMetaHumanPaletteBuildCacheEntry& BuildCache,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnBuildComplete& OnComplete) const
{
	const FBuildItemParams Params
	{
		.ItemPath = ItemPath,
		.WardrobeItem = WardrobeItem,
		.Quality = Quality,
		.OuterForGeneratedObjects = OuterForGeneratedObjects,
		.BuildInput = BuildInput,
		.SortedPinnedSlotSelections = SortedPinnedSlotSelections,
		.SortedItemsToExclude = SortedItemsToExclude
	};

	BuildItem(Params, OnComplete);
}

void UMetaHumanItemEditorPipeline::BuildItemSynchronous(const FBuildItemParams& Params, FMetaHumanPaletteBuiltData& OutBuiltData) const
{
	FSharedEventRef Event;

	BuildItem(
		Params,
		FOnBuildComplete::CreateLambda(
			[&OutBuiltData, Event](FMetaHumanPaletteBuiltData&& BuiltData)
			{
				OutBuiltData = MoveTemp(BuiltData);
				Event->Trigger();
			}));

	Event->Wait();
}

void UMetaHumanItemEditorPipeline::BuildItemSynchronous(
	const FMetaHumanPaletteItemPath& ItemPath,
	TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
	const FInstancedStruct& BuildInput,
	TConstArrayView<FMetaHumanPinnedSlotSelection> SortedPinnedSlotSelections,
	TConstArrayView<FMetaHumanPaletteItemPath> SortedItemsToExclude,
	FMetaHumanPaletteBuildCacheEntry& BuildCache,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	TNotNull<UObject*> OuterForGeneratedObjects,
	FMetaHumanPaletteBuiltData& OutBuiltData) const
{
	const FBuildItemParams Params
	{
		.ItemPath = ItemPath,
		.WardrobeItem = WardrobeItem,
		.Quality = Quality,
		.OuterForGeneratedObjects = OuterForGeneratedObjects,
		.BuildInput = BuildInput,
		.SortedPinnedSlotSelections = SortedPinnedSlotSelections,
		.SortedItemsToExclude = SortedItemsToExclude
	};

	BuildItemSynchronous(Params, OutBuiltData);
}

bool UMetaHumanItemEditorPipeline::TryUnpackItemAssets(
	TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
	const FMetaHumanPaletteItemPath& BaseItemPath,
	FMetaHumanPipelineBuiltDataCollectionMutableView ItemBuiltData,
	const FString& UnpackFolder,
	const FTryUnpackObjectDelegate& TryUnpackObjectDelegate) const
{
	// TODO: Unpack sub-items first

	for (const FMetaHumanGeneratedAssetMetadata& AssetMetadata : ItemBuiltData[BaseItemPath].Metadata)
	{
		if (!AssetMetadata.Object)
		{
			continue;
		}

		FString AssetPackagePath = UnpackFolder;

		if (!AssetMetadata.PreferredSubfolderPath.IsEmpty())
		{
			if (AssetMetadata.bSubfolderIsAbsolute)
			{
				AssetPackagePath = AssetMetadata.PreferredSubfolderPath;
			}
			else
			{
				AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredSubfolderPath;
			}
		}

		if (!AssetMetadata.PreferredName.IsEmpty())
		{
			AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredName;
		}
		else
		{
			AssetPackagePath = AssetPackagePath / AssetMetadata.Object->GetName();
		}

		if (!TryUnpackObjectDelegate.Execute(AssetMetadata.Object, AssetPackagePath))
		{
			return false;
		}
	}

	return true;
}

TNotNull<const UMetaHumanItemPipeline*> UMetaHumanItemEditorPipeline::GetRuntimePipeline() const
{
	// The editor pipeline is assumed to be a direct subobject of the runtime pipeline.
	//
	// Pipelines with a different setup can override this function.

	return CastChecked<UMetaHumanItemPipeline>(GetOuter());
}

TNotNull<const UMetaHumanCharacterPipeline*> UMetaHumanItemEditorPipeline::GetRuntimeCharacterPipeline() const
{
	return GetRuntimePipeline();
}

#endif // WITH_EDITOR
