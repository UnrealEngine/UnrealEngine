// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCollectionEditorPipeline.h"

#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanItemEditorPipeline.h"
#include "MetaHumanItemPipeline.h"
#include "MetaHumanUnpackUtilities.h"

#include "Engine/BlueprintGeneratedClass.h"
#include "Logging/StructuredLog.h"
#include "UObject/Package.h"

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

void UMetaHumanCollectionEditorPipeline::UnpackCollectionAssets(
	TNotNull<const UMetaHumanCollection*> Collection,
	FMetaHumanCollectionBuiltData& CollectionBuiltData,
	const FOnUnpackComplete& OnComplete) const
{
	if (!CollectionBuiltData.IsValid())
	{
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	check(Collection->GetOuter()->IsA<UPackage>());

	TSet<UObject*> AllAssetsToUnpack = UE::MetaHuman::UnpackUtilities::GetDirectSubobjectsOfTopLevelAssetFromStruct(
		FMetaHumanCollectionBuiltData::StaticStruct(), 
		&CollectionBuiltData,
		Collection,
		/* bRecursive */ true);

	// BPGCs are explicitly excluded, because only the corresponding blueprints should be moved.
	//
	// The blueprints will handle updating their generated classes themselves.
	for (TSet<UObject*>::TIterator It = AllAssetsToUnpack.CreateIterator(); It; ++It)
	{
		const UObject* DirectSubobjectOfAsset = *It;

		if (!DirectSubobjectOfAsset
			|| DirectSubobjectOfAsset->IsA<UBlueprintGeneratedClass>()
			|| DirectSubobjectOfAsset->HasAnyFlags(RF_ClassDefaultObject))
		{
			It.RemoveCurrent();
		}
	}

	const FString UnpackFolder = Collection->GetUnpackFolder();

	// The paths of all unpacked assets, so that we can ensure we don't unpack two different 
	// assets to the same path.
	TSet<FString> UnpackedAssetPaths;

	for (const FMetaHumanPipelineBuiltDataCollectionPair& Item : CollectionBuiltData.PaletteBuiltData.ItemBuiltData.View().SortedElements)
	{
		// Only process items directly owned by the collection, i.e. not sub-items
		if (Item.Key != FMetaHumanPaletteItemPath::Collection 
			&& !Item.Key.IsDirectChildPathOf(FMetaHumanPaletteItemPath::Collection))
		{
			continue;
		}

		if (Item.Key == FMetaHumanPaletteItemPath::Collection)
		{
			// Collections that want to do their own unpacking can override UnpackCollectionAssets 
			// and then call Super::UnpackCollectionAssets to unpack any remaining assets.

			if (!UE::MetaHuman::UnpackUtilities::TryUnpackItemAssetsFromMetaData(
				Item.Key,
				CollectionBuiltData.PaletteBuiltData.ItemBuiltData.MutableView().FilterByBasePath(Item.Key),
				UnpackFolder,
				FTryUnpackObjectDelegate::CreateWeakLambda(this, 
					[this, Collection, &UnpackedAssetPaths](TNotNull<UObject*> Object, FString& InOutAssetPackageName)
					{
						return UE::MetaHuman::UnpackUtilities::TryUnpackObject(Object, Collection, InOutAssetPackageName, UnpackedAssetPaths);
					})))
			{
				OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
				return;
			}
		}
		else
		{
			// Invoke the item's pipeline to do any unpacking it wants to do
		
			const UMetaHumanCharacterPalette* ContainingPalette = nullptr;
			FMetaHumanCharacterPaletteItem ResolvedItem;
			if (!Collection->TryResolveItem(Item.Key, ContainingPalette, ResolvedItem)
				|| !ResolvedItem.WardrobeItem)
			{
				OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
				return;
			}

			const UMetaHumanItemEditorPipeline* ItemEditorPipeline = nullptr;
			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			if (Collection->TryResolveItemPipeline(Item.Key, ItemPipeline))
			{
				ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
			}

			// If no item pipeline was found, use the default behavior to unpack based on metadata
			if (!ItemEditorPipeline)
			{
				ItemEditorPipeline = UMetaHumanItemEditorPipeline::StaticClass()->GetDefaultObject<UMetaHumanItemEditorPipeline>();
			}

			if (!ItemEditorPipeline->TryUnpackItemAssets(
				ResolvedItem.WardrobeItem,
				Item.Key,
				CollectionBuiltData.PaletteBuiltData.ItemBuiltData.MutableView().FilterByBasePath(Item.Key),
				UnpackFolder,
				FTryUnpackObjectDelegate::CreateWeakLambda(this, 
					[this, Collection, &UnpackedAssetPaths](TNotNull<UObject*> Object, FString& InOutAssetPackageName)
					{
						return UE::MetaHuman::UnpackUtilities::TryUnpackObject(Object, Collection, InOutAssetPackageName, UnpackedAssetPaths);
					})))
			{
				OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
				return;
			}
		}
	}

	// Unpack any remaining objects that weren't caught by the per-item unpacking above.
	//
	// This is a failsafe catch-all that shouldn't be needed under normal circumstances.
	for (UObject* Obj : AllAssetsToUnpack)
	{
		if (Obj->GetOuter() != Collection)
		{
			// Already unpacked
			continue;
		}

		UE_LOGFMT(LogMetaHumanCharacterPalette, Log, "Unpacking generated object {Obj} with no metadata", Obj->GetFullName());

		FString AssetPackagePath = UnpackFolder / Obj->GetName();

		if (!UE::MetaHuman::UnpackUtilities::TryUnpackObject(Obj, Collection, AssetPackagePath, UnpackedAssetPaths))
		{
			OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
			return;
		}

		// TryUnpackObject should only return true if the object was unpacked
		check(Obj->GetOuter() != Collection);
	}

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded);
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