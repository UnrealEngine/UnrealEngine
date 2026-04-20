// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdEditorPipeline.h"
#include "MetaHumanCrowdBodyMerge.h"
#include "MetaHumanPipelineBuiltDataCollection.h"

#include "Item/MetaHumanCrowdCharacterEditorPipeline.h"
#include "Item/MetaHumanCrowdCharacterPipeline.h"
#include "Item/MetaHumanCrowdGroomEditorPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanCrowdEditorPipelineLocals.h"
#include "MetaHumanCrowdEditorUtilities.h"
#include "MetaHumanCrowdPipeline.h"
#include "MetaHumanItemEditorPipeline.h"
#include "MetaHumanGeometryRemoval.h"
#include "MetaHumanStructHost.h"
#include "MetaHumanCrowdAnimationConfig.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "Engine/SkeletalMesh.h"
#include "Logging/LogMacros.h"
#include "SkeletalMeshTypes.h"
#include "Misc/NotNull.h"
#include "Animation/Skeleton.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"

UMetaHumanCrowdEditorPipeline::UMetaHumanCrowdEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd(UMetaHumanCrowdPipeline::HeadSlotName);
		Slot.BuildInputStruct = FMetaHumanCrowdCharacterBuildInput::StaticStruct();
	}

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd(UMetaHumanCrowdPipeline::BodySlotName);
		Slot.BuildInputStruct = FMetaHumanCrowdCharacterBuildInput::StaticStruct();
	}

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd(UMetaHumanCrowdPipeline::OutfitsSlotName);
		Slot.BuildInputStruct = FMetaHumanCrowdOutfitBuildInput::StaticStruct();
	}
}

void UMetaHumanCrowdEditorPipeline::BuildCollection(const FBuildCollectionParams& Params, const FOnBuildComplete& OnComplete) const
{
	// Make BuiltData visible to GC, in case there's a GC during the build (some items force a GC)
	TStrongObjectPtr<UMetaHumanStructHost> BuiltDataHost = TStrongObjectPtr(NewObject<UMetaHumanStructHost>());
	FMetaHumanCollectionBuiltData* BuiltData = &BuiltDataHost->Struct.InitializeAs<FMetaHumanCollectionBuiltData>();

	TStrongObjectPtr<UMetaHumanStructHost> LocalsHost = TStrongObjectPtr(NewObject<UMetaHumanStructHost>());
	FMetaHumanCrowdEditorPipelineLocals& Locals = LocalsHost->Struct.InitializeAs<FMetaHumanCrowdEditorPipelineLocals>();

	// The collection's own build output
	FMetaHumanPipelineBuiltData& CollectionBuildData = BuiltData->PaletteBuiltData.ItemBuiltData.Edit().Add(FMetaHumanPaletteItemPath());
	FMetaHumanCrowdCollectionBuildOutput& CollectionBuildOutput = CollectionBuildData.BuildOutput.InitializeAs<FMetaHumanCrowdCollectionBuildOutput>();

	if (!TargetSkeleton)
	{
		// TargetSkeleton is required
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
		return;
	}

	// Heads
	for (const FMetaHumanCharacterPaletteItem& Item : Params.Collection->GetItems())
	{
		if (Item.SlotName != UMetaHumanCrowdPipeline::HeadSlotName)
		{
			continue;
		}

		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
		const FMetaHumanPaletteItemKey ItemKey(Item.GetItemKey());
		const FMetaHumanPaletteItemPath ItemPath(ItemKey);

		if (Params.SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		if (!PrincipalAsset || !PrincipalAsset->IsA<UMetaHumanCharacter>())
		{
			continue;
		}

		const UMetaHumanItemPipeline* ItemPipeline = nullptr;
		static_cast<void>(Params.Collection->TryResolveItemPipeline(ItemPath, ItemPipeline));

		if (!ItemPipeline)
		{
			ItemPipeline = GetDefault<UMetaHumanCrowdCharacterPipeline>();
		}

		const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
		if (!ItemEditorPipeline)
		{
			// Can't build this item without an editor pipeline

			// TODO: Log
			continue;
		}

		FInstancedStruct ItemBuildInput;
		FMetaHumanCrowdCharacterBuildInput& CharacterBuildInput = ItemBuildInput.InitializeAs<FMetaHumanCrowdCharacterBuildInput>();
		// Face needs to be modifiable because we strip LODs etc
		CharacterBuildInput.FaceMeshRequirement = EMetaHumanCrowdCharacterMeshRequirement::Modifiable;
		CharacterBuildInput.BodyMeshRequirement = EMetaHumanCrowdCharacterMeshRequirement::NotNeeded;
		CharacterBuildInput.MergedHeadAndBodyMeshRequirement = EMetaHumanCrowdCharacterMeshRequirement::NotNeeded;
		CharacterBuildInput.bGenerateBodyMeasurements = false;

		FMetaHumanPaletteBuiltData ItemBuiltData;

		const UMetaHumanItemEditorPipeline::FBuildItemParams ItemParams
		{
			.ItemPath = ItemPath,
			.WardrobeItem = Item.WardrobeItem,
			.Quality = Params.Collection->GetQuality(),
			.OuterForGeneratedObjects = Params.OuterForGeneratedAssets,
			.BuildInput = MoveTemp(ItemBuildInput),
			.BuildCacheGuid = Params.Collection->BuildCacheGuid
		};

		ItemEditorPipeline->BuildItemSynchronous(ItemParams, ItemBuiltData);

		if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
		{
			const FMetaHumanCrowdCharacterBuildOutput* CharacterOutput = ItemBuiltData.ItemBuiltData.View()[ItemPath].BuildOutput.GetPtr<FMetaHumanCrowdCharacterBuildOutput>();
			if (CharacterOutput && CharacterOutput->FaceMesh)
			{
				FMetaHumanCrowdGroomFitTarget& GroomFitTarget = Locals.HeadGroomFitTargets.Add(ItemKey);
				GroomFitTarget.OptionalCharacter = Cast<UMetaHumanCharacter>(PrincipalAsset);
				GroomFitTarget.TargetMesh = CharacterOutput->FaceMesh;

				// Transform the character pipeline's build output into the collection-level head build output
				FMetaHumanPaletteBuiltData HeadBuiltData;
				FMetaHumanPipelineBuiltData& HeadPipelineBuiltData = HeadBuiltData.ItemBuiltData.Edit().Add(ItemPath);
				FMetaHumanCrowdCollectionHeadBuildOutput& HeadBuildOutput = HeadPipelineBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdCollectionHeadBuildOutput>();
				HeadBuildOutput.FaceMesh = CharacterOutput->FaceMesh;
				HeadPipelineBuiltData.DefaultUnpackSubfolder = ItemBuiltData.ItemBuiltData.View()[ItemPath].DefaultUnpackSubfolder;
				HeadPipelineBuiltData.Metadata = MoveTemp(ItemBuiltData.ItemBuiltData.MutableView()[ItemPath].Metadata);

				BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(HeadBuiltData));
			}
		}
	}

	// Bodies
	for (const FMetaHumanCharacterPaletteItem& Item : Params.Collection->GetItems())
	{
		if (Item.SlotName != UMetaHumanCrowdPipeline::BodySlotName)
		{
			continue;
		}

		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
		const FMetaHumanPaletteItemKey ItemKey(Item.GetItemKey());
		const FMetaHumanPaletteItemPath ItemPath(ItemKey);

		if (Params.SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		if (!PrincipalAsset || !PrincipalAsset->IsA<UMetaHumanCharacter>())
		{
			continue;
		}

		const UMetaHumanItemPipeline* ItemPipeline = nullptr;
		static_cast<void>(Params.Collection->TryResolveItemPipeline(ItemPath, ItemPipeline));

		if (!ItemPipeline)
		{
			ItemPipeline = GetDefault<UMetaHumanCrowdCharacterPipeline>();
		}

		const UMetaHumanItemEditorPipeline* ItemEditorPipeline = ItemPipeline->GetEditorPipeline();
		if (!ItemEditorPipeline)
		{
			// Can't build this item without an editor pipeline

			// TODO: Log
			continue;
		}

		FInstancedStruct ItemBuildInput;
		FMetaHumanCrowdCharacterBuildInput& CharacterBuildInput = ItemBuildInput.InitializeAs<FMetaHumanCrowdCharacterBuildInput>();
		CharacterBuildInput.FaceMeshRequirement = EMetaHumanCrowdCharacterMeshRequirement::NotNeeded;
		CharacterBuildInput.BodyMeshRequirement = EMetaHumanCrowdCharacterMeshRequirement::Modifiable;
		// The merged mesh is only used for outfit fitting, so it can be read only
		CharacterBuildInput.MergedHeadAndBodyMeshRequirement = EMetaHumanCrowdCharacterMeshRequirement::ReadOnly;
		CharacterBuildInput.bGenerateBodyMeasurements = true;

		FMetaHumanPaletteBuiltData ItemBuiltData;

		const UMetaHumanItemEditorPipeline::FBuildItemParams ItemParams
		{
			.ItemPath = ItemPath,
			.WardrobeItem = Item.WardrobeItem,
			.Quality = Params.Collection->GetQuality(),
			.OuterForGeneratedObjects = Params.OuterForGeneratedAssets,
			.BuildInput = MoveTemp(ItemBuildInput),
			.BuildCacheGuid = Params.Collection->BuildCacheGuid
		};

		ItemEditorPipeline->BuildItemSynchronous(ItemParams, ItemBuiltData);

		if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
		{
			if (const FMetaHumanCrowdCharacterBuildOutput* CharacterOutput = ItemBuiltData.ItemBuiltData.View()[ItemPath].BuildOutput.GetPtr<FMetaHumanCrowdCharacterBuildOutput>())
			{
				if (CharacterOutput->MergedHeadAndBodyMesh)
				{
					const FMetaHumanCrowdOutfitFitTarget FitTarget
					{
						.BodyCharacter = Cast<UMetaHumanCharacter>(PrincipalAsset),
						.MergedHeadAndBodyMesh = CharacterOutput->MergedHeadAndBodyMesh
					};

					Locals.OutfitFitTargets.Add(ItemKey, FitTarget);
				}
			}

			BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
		}
	}

	// Outfits and hair
	for (const FMetaHumanCharacterPaletteItem& Item : Params.Collection->GetItems())
	{
		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
		const FMetaHumanPaletteItemKey ItemKey(Item.GetItemKey());
		const FMetaHumanPaletteItemPath ItemPath(ItemKey);

		if (Params.SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		const UMetaHumanItemPipeline* ItemPipeline = nullptr;
		static_cast<void>(Params.Collection->TryResolveItemPipeline(ItemPath, ItemPipeline));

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
			OutfitBuildInput.FitTargets = Locals.OutfitFitTargets;
			OutfitBuildInput.TargetSkeleton = TargetSkeleton;
			OutfitBuildInput.LODsToKeep = BodyLODsToKeep;
			OutfitBuildInput.bGenerateNaniteMeshes = bGenerateNaniteMeshes;
			OutfitBuildInput.OutfitResizeDataflowAsset = OutfitResizeDataflowAsset;

			FMetaHumanPaletteBuiltData ItemBuiltData;

			const UMetaHumanItemEditorPipeline::FBuildItemParams ItemParams
			{
				.ItemPath = ItemPath,
				.WardrobeItem = Item.WardrobeItem,
				.Quality = Params.Collection->GetQuality(),
				.OuterForGeneratedObjects = Params.OuterForGeneratedAssets,
				.BuildInput = MoveTemp(ItemBuildInput),
				.BuildCacheGuid = Params.Collection->BuildCacheGuid
			};

			ItemEditorPipeline->BuildItemSynchronous(ItemParams, ItemBuiltData);

			if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
			{
				BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
			}
		}
		else if (RealSlotName == UE::MetaHuman::CharacterPipelineSlots::Hair
			|| RealSlotName == UE::MetaHuman::CharacterPipelineSlots::Eyebrows
			|| RealSlotName == UE::MetaHuman::CharacterPipelineSlots::Eyelashes
			|| RealSlotName == UE::MetaHuman::CharacterPipelineSlots::Mustache
			|| RealSlotName == UE::MetaHuman::CharacterPipelineSlots::Beard)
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
			GroomBuildInput.FitTargets = Locals.HeadGroomFitTargets;
			GroomBuildInput.TargetSkeleton = TargetSkeleton;
			GroomBuildInput.GroomLODsToUse = FaceLODsToKeep;
			GroomBuildInput.bGenerateNaniteMeshes = bGenerateNaniteMeshes;

			FMetaHumanPaletteBuiltData ItemBuiltData;

			const UMetaHumanItemEditorPipeline::FBuildItemParams ItemParams
			{
				.ItemPath = ItemPath,
				.WardrobeItem = Item.WardrobeItem,
				.Quality = Params.Collection->GetQuality(),
				.OuterForGeneratedObjects = Params.OuterForGeneratedAssets,
				.BuildInput = MoveTemp(ItemBuildInput),
				.BuildCacheGuid = Params.Collection->BuildCacheGuid
			};

			ItemEditorPipeline->BuildItemSynchronous(ItemParams, ItemBuiltData);

			if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
			{
				BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
			}
		}
	}

	// Apply post pipeline steps to body meshes
	for (const FMetaHumanPipelineBuiltDataCollectionPair& Pair : BuiltData->PaletteBuiltData.ItemBuiltData.View().SortedElements)
	{
		if (Pair.Value.SlotName != UMetaHumanCrowdPipeline::BodySlotName)
		{
			continue;
		}

		if (const FMetaHumanCrowdCharacterBuildOutput* CharacterOutput = Pair.Value.BuildOutput.GetPtr<FMetaHumanCrowdCharacterBuildOutput>())
		{
			USkeletalMesh* Mesh = CharacterOutput->BodyMesh;
			if (Mesh)
			{
				FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

				FMetaHumanCharacterEditorBuild::StripLODsFromMesh(Mesh, BodyLODsToKeep);
			
				if (bGenerateNaniteMeshes)
				{
					UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(Mesh);
				}

				UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(Mesh);
				if (!UE::MetaHuman::CrowdEditorUtilities::TryRebindToSkeleton(Mesh, TargetSkeleton))
				{
					OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
					return;
				}
			}
		}
	}

	// Apply post pipeline steps to head meshes
	for (const FMetaHumanPipelineBuiltDataCollectionPair& Pair : BuiltData->PaletteBuiltData.ItemBuiltData.View().SortedElements)
	{
		if (Pair.Value.SlotName != UMetaHumanCrowdPipeline::HeadSlotName)
		{
			continue;
		}

		if (const FMetaHumanCrowdCollectionHeadBuildOutput* HeadOutput = Pair.Value.BuildOutput.GetPtr<FMetaHumanCrowdCollectionHeadBuildOutput>())
		{
			USkeletalMesh* Mesh = HeadOutput->FaceMesh;
			if (Mesh)
			{
				FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

				FMetaHumanCharacterEditorBuild::StripLODsFromMesh(Mesh, FaceLODsToKeep);
			
				if (bGenerateNaniteMeshes)
				{
					UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(Mesh);
				}

				UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(Mesh);
				if (!UE::MetaHuman::CrowdEditorUtilities::TryRebindToSkeleton(Mesh, TargetSkeleton))
				{
					OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
					return;
				}
			}
		}
	}
	
	// Merge body geometry onto outfit meshes
	CollectionBuildOutput.bBodyGeometryMergedOntoClothing = false;
	if (Params.Collection->GetQuality() == EMetaHumanCharacterPaletteBuildQuality::Production
		&& bApplyHiddenFaceMaps)
	{
		using namespace UE::MetaHuman;

		TMap<FMetaHumanPaletteItemKey, USkeletalMesh*> BodyMeshMap;
		bool bAnySlotHasFaceMap = false;

		// Build SlotArray from the pipeline specification, iterating slots whose build output is FMetaHumanCrowdOutfitBuildOutput.
		// The order of slots in the pipeline spec determines slot priority during the merge process (lower index = higher priority).
		const UMetaHumanCharacterPipelineSpecification* PipelineSpec = GetRuntimePipeline()->GetSpecification();
		TArray<CrowdBodyMerge::FSlotData> SlotArray;
		{
			for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SpecSlotPair : PipelineSpec->Slots)
			{
				// Resolve virtual slots to their real slot to check the build output struct.
				const TOptional<FName> RealSlotName = PipelineSpec->ResolveRealSlotName(SpecSlotPair.Key);
				if (!RealSlotName.IsSet())
				{
					continue;
				}

				const FMetaHumanCharacterPipelineSlot* RealSlot = PipelineSpec->Slots.Find(RealSlotName.GetValue());
				if (!RealSlot || RealSlot->BuildOutputStruct != FMetaHumanCrowdOutfitBuildOutput::StaticStruct())
				{
					continue;
				}

				CrowdBodyMerge::FSlotData& SlotData = SlotArray.AddDefaulted_GetRef();
				SlotData.VirtualSlotName = SpecSlotPair.Key;
				SlotData.SlotColor = SpecSlotPair.Value.SlotColor;

				if (SlotArray.Num() >= CrowdBodyMerge::UnclaimedSlotIndex)
				{
					UE_LOG(LogMetaHumanCrowdEditor, Warning, TEXT("CrowdBodyMerge: Too many clothing slots (max %d). Extra slots will be ignored."), CrowdBodyMerge::UnclaimedSlotIndex - 1);
					break;
				}
			}
		}

		// Collect body meshes from built data
		for (const FMetaHumanPipelineBuiltDataCollectionPair& Pair : BuiltData->PaletteBuiltData.ItemBuiltData.View().SortedElements)
		{
			if (Pair.Value.SlotName == UMetaHumanCrowdPipeline::BodySlotName)
			{
				const FMetaHumanCrowdCharacterBuildOutput* BodyOutput = Pair.Value.BuildOutput.GetPtr<FMetaHumanCrowdCharacterBuildOutput>();
				if (BodyOutput && BodyOutput->BodyMesh)
				{
					BodyMeshMap.Add(Pair.Key.GetPathEntry(Pair.Key.GetNumPathEntries() - 1), BodyOutput->BodyMesh);
				}
			}
		}

		// Collect outfit items grouped by virtual slot name
		for (const FMetaHumanPipelineBuiltDataCollectionPair& Pair : BuiltData->PaletteBuiltData.ItemBuiltData.View().SortedElements)
		{
			const FMetaHumanCrowdOutfitBuildOutput* OutfitOutput = Pair.Value.BuildOutput.GetPtr<FMetaHumanCrowdOutfitBuildOutput>();
			if (!OutfitOutput)
			{
				continue;
			}

			const FName VirtualSlotName = Pair.Value.SlotName;
			CrowdBodyMerge::FSlotData* SlotData = SlotArray.FindByPredicate([VirtualSlotName](const CrowdBodyMerge::FSlotData& S) { return S.VirtualSlotName == VirtualSlotName; });
			if (!SlotData)
			{
				continue;
			}

			CrowdBodyMerge::FSlotItemData& ItemData = SlotData->Items.AddDefaulted_GetRef();

			for (const TPair<FMetaHumanPaletteItemKey, TObjectPtr<USkeletalMesh>>& OutfitPair : OutfitOutput->BodyToOutfitMeshMap)
			{
				ItemData.BodyToOutfitMeshMap.Add(OutfitPair.Key, OutfitPair.Value);
			}

			// Convert hidden face map texture to CPU image
			if (OutfitOutput->BodyHiddenFaceMap.Texture)
			{
				TArray<UE::MetaHuman::GeometryRemoval::FHiddenFaceMapTexture> FaceMapTextures;
				FaceMapTextures.Add(OutfitOutput->BodyHiddenFaceMap);

				TArray<UE::MetaHuman::GeometryRemoval::FHiddenFaceMapImage> FaceMapImages;
				FText FailureReason;

				if (UE::MetaHuman::GeometryRemoval::TryConvertHiddenFaceMapTexturesToImages(FaceMapTextures, FaceMapImages, FailureReason)
					&& FaceMapImages.Num() > 0)
				{
					ItemData.BodyHiddenFaceMapImage = MoveTemp(FaceMapImages[0]);
					ItemData.bHasValidFaceMap = true;
					bAnySlotHasFaceMap = true;
				}
			}
		}

		// Only perform the merge if at least one slot has a face map
		if (bAnySlotHasFaceMap && BodyMeshMap.Num() > 0)
		{
			const FString DebugImagePath = FPaths::ProjectSavedDir() / FString::Printf(TEXT("SlotOwnership_%s.png"), *Params.Collection->GetName());

			CrowdBodyMerge::MergeBodyOntoOutfits(BodyMeshMap, SlotArray, TargetSkeleton, DebugImagePath);
			CollectionBuildOutput.bBodyGeometryMergedOntoClothing = true;
		}
	}

	if (AnimationConfig)
	{
		for (TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdGroomFitTarget>& HeadGroomFitTarget : Locals.HeadGroomFitTargets)
		{
			// This is non-const because BakeAnimation requires it, but in practice BakeAnimation 
			// is not expected to modify it.
			USkeletalMesh* HeadMesh = HeadGroomFitTarget.Value.TargetMesh;
			if (!HeadMesh)
			{
				continue;
			}

			const FMetaHumanPaletteItemPath HeadItemPath(HeadGroomFitTarget.Key);
			FMetaHumanPipelineBuiltData* HeadItemBuiltData = BuiltData->PaletteBuiltData.ItemBuiltData.MutableView().Find(HeadItemPath);
			if (!HeadItemBuiltData)
			{
				continue;
			}

			FMetaHumanCrowdCollectionHeadBuildOutput* HeadBuildOutput = HeadItemBuiltData->BuildOutput.GetMutablePtr<FMetaHumanCrowdCollectionHeadBuildOutput>();
			if (!HeadBuildOutput)
			{
				continue;
			}

			const FString HeadCharacterName = HeadGroomFitTarget.Value.OptionalCharacter
				? HeadGroomFitTarget.Value.OptionalCharacter->GetName()
				: HeadMesh->GetName();

			// Bake face animations (after RebindToSkeleton so the mesh is already on TargetSkeleton),
			// then merge with the corresponding body animation into a single sequence on TargetSkeleton.
			// Collect all merged sequences in order matching AnimationsToBake, then build one ASTPD.
			TArray<TObjectPtr<UAnimSequence>> MergedSequences;

			// TODO: No API currently available to set this directly, so using reflection here
			FArrayProperty* SequencesProp = CastField<FArrayProperty>(UAnimSequenceTransformProviderData::StaticClass()->FindPropertyByName(TEXT("Sequences")));
			if (!ensure(SequencesProp))
			{
				continue;
			}

			FStructProperty* SeqStructProp = CastField<FStructProperty>(SequencesProp->Inner);
			if (!ensure(SeqStructProp))
			{
				continue;
			}

			FObjectPropertyBase* AnimSeqProp = CastField<FObjectPropertyBase>(SeqStructProp->Struct->FindPropertyByName(TEXT("Sequence")));
			if (!ensure(AnimSeqProp))
			{
				continue;
			}

			FArrayProperty* LayersProp = CastField<FArrayProperty>(UAnimSequenceTransformProviderData::StaticClass()->FindPropertyByName(TEXT("Layers")));
			if (!ensure(LayersProp))
			{
				continue;
			}

			for (const FMetaHumanCrowdBakeAnimationData& AnimEntry : AnimationConfig->AnimationsToBake)
			{
				if (AnimEntry.Name.IsNone() || (!AnimEntry.FaceAnimSequence && !AnimEntry.BodyAnimSequence))
				{
					continue;
				}

				// Bake face animation through PostProcess ABP (RigLogic) if provided.
				UAnimSequence* BakedFaceAnim = nullptr;

				if (AnimEntry.FaceAnimSequence)
				{
					const FString FaceAnimAssetName = FString::Format(TEXT("{0}_{1}_face"), { HeadCharacterName, AnimEntry.FaceAnimSequence->GetName() });
					
					// Use GetTransientPackage() so the intermediate face-only asset is never saved or unpacked.
					BakedFaceAnim = UE::MetaHuman::CrowdEditorUtilities::BakeAnimation(
						AnimEntry.FaceAnimSequence,
						HeadMesh,
						FaceAnimAssetName,
						GetTransientPackage());

					if (!BakedFaceAnim)
					{
						UE_LOGF(LogMetaHumanCrowdEditor, Warning, "Failed to bake face animation '%ls' for '%ls'. Merged animation will contain body tracks only.",
							*AnimEntry.FaceAnimSequence->GetName(),
							*HeadCharacterName);
					}
				}

				// Merge body animation with baked face tracks on top.
				const FString MergedAssetName = FString::Format(TEXT("{0}_{1}"), { HeadCharacterName, AnimEntry.Name.ToString() });

				UAnimSequence* MergedAnimation = UE::MetaHuman::CrowdEditorUtilities::MergeAnimations(
					BakedFaceAnim,
					AnimEntry.BodyAnimSequence,
					TargetSkeleton,
					MergedAssetName,
					Params.OuterForGeneratedAssets,
					AnimationConfig->FaceRootBoneName);

				if (MergedAnimation)
				{
					MergedSequences.Add(MergedAnimation);
					HeadItemBuiltData->Metadata.Emplace(
						MergedAnimation,
						TEXT("Animations"),
						MergedAssetName);
				}
			}

			// Create the root ASTPD as a saved asset in the collection
			if (!MergedSequences.IsEmpty())
			{
				UAnimSequenceTransformProviderData* RootProvider = NewObject<UAnimSequenceTransformProviderData>(Params.OuterForGeneratedAssets, *HeadCharacterName, RF_Public);

				FScriptArrayHelper SequencesHelper(SequencesProp, SequencesProp->ContainerPtrToValuePtr<void>(RootProvider));

				for (UAnimSequence* Sequence : MergedSequences)
				{
					const int32 NewIdx = SequencesHelper.AddValue();
					AnimSeqProp->SetObjectPropertyValue_InContainer(SequencesHelper.GetRawPtr(NewIdx), Sequence);
				}

				// Adds one default-constructed FAnimSequenceTransformProviderLayer
				FScriptArrayHelper LayersHelper(LayersProp, LayersProp->ContainerPtrToValuePtr<void>(RootProvider));
				LayersHelper.AddValue();

				HeadBuildOutput->BakedAnimRootProvider = RootProvider;

				HeadItemBuiltData->Metadata.Emplace(RootProvider, TEXT("Animations"), HeadCharacterName);
			}
		}
	}

	TSharedRef<FMetaHumanCollectionBuiltData> BuildDataShared = MakeShared<FMetaHumanCollectionBuiltData>();
	*BuildDataShared = MoveTemp(*BuiltData);
	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded, BuildDataShared);
}

bool UMetaHumanCrowdEditorPipeline::CanBuild() const
{
	return true;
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

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdEditorPipeline::GetSpecification() const
{
	return Specification;
}
