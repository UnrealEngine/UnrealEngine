// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdEditorPipeline.h"

#include "Item/MetaHumanCrowdGroomEditorPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterGeneratedAssets.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCrowdPipeline.h"
#include "MetaHumanItemEditorPipeline.h"

#include "Engine/SkeletalMesh.h"

UMetaHumanCrowdEditorPipeline::UMetaHumanCrowdEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
}

void UMetaHumanCrowdEditorPipeline::BuildCollection(
	TNotNull<const UMetaHumanCollection*> Collection,
	TNotNull<UObject*> OuterForGeneratedAssets,
	const TArray<FMetaHumanPinnedSlotSelection>& SortedPinnedSlotSelections,
	const TArray<FMetaHumanPaletteItemPath>& SortedItemsToExclude,
	const FInstancedStruct& BuildInput,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete) const
{
	TSharedRef<FMetaHumanCollectionBuiltData> BuiltData = MakeShared<FMetaHumanCollectionBuiltData>();

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget> OutfitFitTargets;
	TMap<TSoftObjectPtr<UMetaHumanCharacter>, TObjectPtr<USkeletalMesh>> HeadMeshes;

	for (const FMetaHumanCharacterPaletteItem& Item : Collection->GetItems())
	{
		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
		const FMetaHumanPaletteItemKey ItemKey(Item.GetItemKey());
		const FMetaHumanPaletteItemPath ItemPath(ItemKey);

		if (SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		if (Item.SlotName == UMetaHumanCrowdPipeline::HeadSlotName)
		{
			if (!PrincipalAsset || !PrincipalAsset->IsA<UMetaHumanCharacter>())
			{
				continue;
			}

			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			static_cast<void>(Collection->TryResolveItemPipeline(ItemPath, ItemPipeline));

			if (!ItemPipeline)
			{
				ItemPipeline = GetDefault<UMetaHumanCrowdHeadPipeline>();
			}

			const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
			if (!ItemEditorPipeline)
			{
				// Can't build this item without an editor pipeline

				// TODO: Log
				continue;
			}

			// TODO: There should be more checking here to make sure the item pipeline is 
			// compatible with this slot. This currently involves a lot of boilerplate, which
			// I don't want to add here. Once the boilerplate has been refactored to a nice 
			// helper function, we can call that from here to do the necessary checks.

			FMetaHumanPaletteBuildCacheEntry BuildCache;
			FMetaHumanPaletteBuiltData ItemBuiltData;

			ItemEditorPipeline->BuildItemSynchronous(
				ItemPath,
				Item.WardrobeItem,
				FInstancedStruct(),
				TArray<FMetaHumanPinnedSlotSelection>(),
				TArray<FMetaHumanPaletteItemPath>(),
				BuildCache,
				Quality,
				TargetPlatform,
				OuterForGeneratedAssets,
				ItemBuiltData);

			if (ItemBuiltData.HasBuildOutputForItem(ItemPath))
			{
				if (const FMetaHumanCrowdHeadBuildOutput* HeadOutput = ItemBuiltData.ItemBuiltData[ItemPath].BuildOutput.GetPtr<FMetaHumanCrowdHeadBuildOutput>())
				{
					if (HeadOutput->HeadMesh)
					{
						HeadMeshes.Add(CastChecked<UMetaHumanCharacter>(PrincipalAsset), HeadOutput->HeadMesh);
					}
				}
			}

			BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
		}
		else if (Item.SlotName == UMetaHumanCrowdPipeline::BodySlotName)
		{
			UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(PrincipalAsset);
			USkeletalMesh* SourceMesh = Cast<USkeletalMesh>(PrincipalAsset);
			if (!Character && !SourceMesh)
			{
				continue;
			}

			const FMetaHumanCharacterGeneratedAssetOptions Options
			{
				.bGenerateFaceMesh = false,
				.bGenerateMergedHeadAndBodyMesh = true,
				.bGenerateBodyMeasurements = true
			};

			FMetaHumanCharacterGeneratedAssets GeneratedAssets;
			if (Character && !MetaHumanCharacterEditorSubsystem->TryGenerateCharacterAssets(Character, OuterForGeneratedAssets, Options, GeneratedAssets))
			{
				continue;
			}

			if (GeneratedAssets.BodyMesh)
			{
				FMetaHumanCharacterEditorBuild::StripLODsFromMesh(GeneratedAssets.BodyMesh, { 1 });
			}

			FInstancedStruct ItemBuildOutput;
			FMetaHumanCrowdBodyBuildOutput& BodyBuildOutput = ItemBuildOutput.InitializeAs<FMetaHumanCrowdBodyBuildOutput>();
			BodyBuildOutput.BodyMesh = Character ? GeneratedAssets.BodyMesh : TObjectPtr<USkeletalMesh>(SourceMesh);

			if (BodyBuildOutput.BodyMesh)
			{
				FMetaHumanPipelineBuiltData ItemBuiltData;
				ItemBuiltData.SlotName = Item.SlotName;
				ItemBuiltData.BuildOutput = MoveTemp(ItemBuildOutput);
				// TODO: Is Metadata required? Note that there will be generated textures etc as well
				//ItemBuiltData.Metadata.

				BuiltData->PaletteBuiltData.ItemBuiltData.Add(ItemPath, MoveTemp(ItemBuiltData));

				if (GeneratedAssets.MergedHeadAndBodyMesh)
				{
					const FMetaHumanCrowdOutfitFitTarget FitTarget
					{
						.BodyCharacter = Character,
						.MergedHeadAndBodyMesh = GeneratedAssets.MergedHeadAndBodyMesh
					};

					OutfitFitTargets.Add(ItemKey, FitTarget);
				}
			}
		}
	}

	// Outfits and hair
	for (const FMetaHumanCharacterPaletteItem& Item : Collection->GetItems())
	{
		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
		const FMetaHumanPaletteItemKey ItemKey(Item.GetItemKey());
		const FMetaHumanPaletteItemPath ItemPath(ItemKey);

		if (SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		const UMetaHumanItemPipeline* ItemPipeline = nullptr;
		static_cast<void>(Collection->TryResolveItemPipeline(ItemPath, ItemPipeline));

		const TOptional<FName> RealSlotName = GetRuntimePipeline()->GetSpecification()->ResolveRealSlotName(Item.SlotName);
		if (!RealSlotName.IsSet())
		{
			continue;
		}

		if (RealSlotName == UMetaHumanCrowdPipeline::OutfitsSlotName)
		{
			if (!ItemPipeline)
			{
				ItemPipeline = GetDefault<UMetaHumanCrowdOutfitPipeline>();
			}

			const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
			if (!ItemEditorPipeline)
			{
				// Can't build this item without an editor pipeline

				// TODO: Log
				continue;
			}

			// TODO: There should be more checking here to make sure the item pipeline is 
			// compatible with this slot. This currently involves a lot of boilerplate, which
			// I don't want to add here. Once the boilerplate has been refactored to a nice 
			// helper function, we can call that from here to do the necessary checks.

			FInstancedStruct ItemBuildInput;
			FMetaHumanCrowdOutfitBuildInput& OutfitBuildInput = ItemBuildInput.InitializeAs<FMetaHumanCrowdOutfitBuildInput>();
			OutfitBuildInput.FitTargets = OutfitFitTargets;

			FMetaHumanPaletteBuildCacheEntry BuildCache;
			FMetaHumanPaletteBuiltData ItemBuiltData;

			ItemEditorPipeline->BuildItemSynchronous(
				ItemPath,
				Item.WardrobeItem,
				ItemBuildInput,
				TArray<FMetaHumanPinnedSlotSelection>(),
				TArray<FMetaHumanPaletteItemPath>(),
				BuildCache,
				Quality,
				TargetPlatform,
				OuterForGeneratedAssets,
				ItemBuiltData);

			BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
		}
		else if (RealSlotName == UMetaHumanCrowdPipeline::HairSlotName
			|| RealSlotName == UMetaHumanCrowdPipeline::EyebrowsSlotName
			|| RealSlotName == UMetaHumanCrowdPipeline::EyelashesSlotName)
		{
			if (!ItemPipeline)
			{
				ItemPipeline = GetDefault<UMetaHumanCrowdGroomPipeline>();
			}

			const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
			if (!ItemEditorPipeline)
			{
				// Can't build this item without an editor pipeline

				// TODO: Log
				continue;
			}

			// TODO: There should be more checking here to make sure the item pipeline is 
			// compatible with this slot. This currently involves a lot of boilerplate, which
			// I don't want to add here. Once the boilerplate has been refactored to a nice 
			// helper function, we can call that from here to do the necessary checks.

			FInstancedStruct ItemBuildInput;
			FMetaHumanCrowdGroomBuildInput& GroomBuildInput = ItemBuildInput.InitializeAs<FMetaHumanCrowdGroomBuildInput>();
			// For now we build every groom for every head. In future we may be more selective.
			GroomBuildInput.BindingMeshes = HeadMeshes;

			FMetaHumanPaletteBuildCacheEntry BuildCache;
			FMetaHumanPaletteBuiltData ItemBuiltData;

			ItemEditorPipeline->BuildItemSynchronous(
				ItemPath,
				Item.WardrobeItem,
				ItemBuildInput,
				TArray<FMetaHumanPinnedSlotSelection>(),
				TArray<FMetaHumanPaletteItemPath>(),
				BuildCache,
				Quality,
				TargetPlatform,
				OuterForGeneratedAssets,
				ItemBuiltData);

			BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
		}
	}

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded, BuiltData);
}

bool UMetaHumanCrowdEditorPipeline::CanBuild() const
{
	return true;
}

void UMetaHumanCrowdEditorPipeline::UnpackCollectionAssets(
	TNotNull<UMetaHumanCollection*> Collection,
	FMetaHumanCollectionBuiltData& CollectionBuiltData,
	const FOnUnpackComplete& OnComplete) const
{
	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
}

bool UMetaHumanCrowdEditorPipeline::TryUnpackInstanceAssets(
	TNotNull<UMetaHumanCharacterInstance*> Instance,
	FInstancedStruct& AssemblyOutput,
	TArray<FMetaHumanGeneratedAssetMetadata>& AssemblyAssetMetadata,
	const FString& TargetFolder) const
{
	return false;
}

TSubclassOf<AActor> UMetaHumanCrowdEditorPipeline::GetEditorActorClass() const
{
	return AMetaHumanCharacterEditorActor::StaticClass();
}

bool UMetaHumanCrowdEditorPipeline::ShouldGenerateCollectionAndInstanceAssets() const
{
	return false;
}

UBlueprint* UMetaHumanCrowdEditorPipeline::WriteActorBlueprint(const FWriteBlueprintSettings& InWriteBlueprintSettings) const
{
	return nullptr;
}

bool UMetaHumanCrowdEditorPipeline::UpdateActorBlueprint(
	const UMetaHumanCharacterInstance* InCharacterInstance,
	UBlueprint* InBlueprint) const
{
	return false;
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdEditorPipeline::GetSpecification() const
{
	return Specification;
}
