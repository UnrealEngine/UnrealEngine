// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdEditorPipeline.h"

#include "Item/MetaHumanCrowdGroomEditorPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanCrowdHeadEditorPipeline.h"
#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterGeneratedAssets.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanCrowdEditorPipelineLocals.h"
#include "MetaHumanCrowdEditorUtilities.h"
#include "MetaHumanCrowdPipeline.h"
#include "MetaHumanItemEditorPipeline.h"
#include "MetaHumanStructHost.h"
#include "MetaHumanCrowdAnimationConfig.h"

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
		Slot.BuildInputStruct = FMetaHumanCrowdHeadBuildInput::StaticStruct();
	}

	{
		FMetaHumanCharacterPipelineSlotEditorData& Slot = Specification->SlotEditorData.FindOrAdd(UMetaHumanCrowdPipeline::OutfitsSlotName);
		Slot.BuildInputStruct = FMetaHumanCrowdOutfitBuildInput::StaticStruct();
	}
}

void UMetaHumanCrowdEditorPipeline::BuildCollection(const FBuildCollectionParams& Params, const FOnBuildComplete& OnComplete) const
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = UMetaHumanCharacterEditorSubsystem::Get();

	// Make BuiltData visible to GC, in case there's a GC during the build (some items force a GC)
	TStrongObjectPtr<UMetaHumanStructHost> BuiltDataHost = TStrongObjectPtr(NewObject<UMetaHumanStructHost>());
	FMetaHumanCollectionBuiltData* BuiltData = &BuiltDataHost->Struct.InitializeAs<FMetaHumanCollectionBuiltData>();

	TStrongObjectPtr<UMetaHumanStructHost> LocalsHost = TStrongObjectPtr(NewObject<UMetaHumanStructHost>());
	FMetaHumanCrowdEditorPipelineLocals& Locals = LocalsHost->Struct.InitializeAs<FMetaHumanCrowdEditorPipelineLocals>();

	if (!TargetSkeleton)
	{
		// TargetSkeleton is required
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed, nullptr);
		return;
	}

	for (const FMetaHumanCharacterPaletteItem& Item : Params.Collection->GetItems())
	{
		UObject* PrincipalAsset = Item.LoadPrincipalAssetSynchronous();
		const FMetaHumanPaletteItemKey ItemKey(Item.GetItemKey());
		const FMetaHumanPaletteItemPath ItemPath(ItemKey);

		if (Params.SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		if (Item.SlotName == UMetaHumanCrowdPipeline::HeadSlotName)
		{
			if (!PrincipalAsset || 
				!(PrincipalAsset->IsA<UMetaHumanCharacter>() || PrincipalAsset->IsA<USkeletalMesh>()))
			{
				continue;
			}

			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			static_cast<void>(Params.Collection->TryResolveItemPipeline(ItemPath, ItemPipeline));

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

			FInstancedStruct ItemBuildInput;
			FMetaHumanCrowdHeadBuildInput& HeadBuildInput = ItemBuildInput.InitializeAs<FMetaHumanCrowdHeadBuildInput>();
			HeadBuildInput.bGenerateNaniteMeshes = bGenerateNaniteMeshes;

			FMetaHumanPaletteBuiltData ItemBuiltData;

			const UMetaHumanItemEditorPipeline::FBuildItemParams ItemParams
			{
				.ItemPath = ItemPath,
				.WardrobeItem = Item.WardrobeItem,
				.Quality = Params.Collection->GetQuality(),
				.OuterForGeneratedObjects = Params.OuterForGeneratedAssets,
				.BuildInput = MoveTemp(ItemBuildInput)
			};

			ItemEditorPipeline->BuildItemSynchronous(ItemParams, ItemBuiltData);

			if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
			{
				if (const FMetaHumanCrowdHeadBuildOutput* HeadOutput = ItemBuiltData.ItemBuiltData.View()[ItemPath].BuildOutput.GetPtr<FMetaHumanCrowdHeadBuildOutput>())
				{
					if (HeadOutput->HeadMesh)
					{
						FMetaHumanCrowdGroomFitTarget& GroomFitTarget = Locals.HeadGroomFitTargets.Add(ItemKey);
						GroomFitTarget.OptionalCharacter = Cast<UMetaHumanCharacter>(PrincipalAsset);
						GroomFitTarget.TargetMesh = HeadOutput->HeadMesh;
					}
				}

				BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
			}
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
			if (Character && !MetaHumanCharacterEditorSubsystem->TryGenerateCharacterAssets(Character, Params.OuterForGeneratedAssets, Options, GeneratedAssets))
			{
				continue;
			}

			if (GeneratedAssets.BodyMesh)
			{
				FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(GeneratedAssets.BodyMesh);

				FMetaHumanCharacterEditorBuild::StripLODsFromMesh(GeneratedAssets.BodyMesh, BodyLODsToKeep);

				if (bGenerateNaniteMeshes)
				{
					UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(GeneratedAssets.BodyMesh);
				}

				UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(GeneratedAssets.BodyMesh);
				UE::MetaHuman::CrowdEditorUtilities::RebindToSkeleton(GeneratedAssets.BodyMesh, TargetSkeleton);
			}

			FInstancedStruct ItemBuildOutput;
			FMetaHumanCrowdBodyBuildOutput& BodyBuildOutput = ItemBuildOutput.InitializeAs<FMetaHumanCrowdBodyBuildOutput>();
			BodyBuildOutput.BodyMesh = Character ? GeneratedAssets.BodyMesh : TObjectPtr<USkeletalMesh>(SourceMesh);

			if (BodyBuildOutput.BodyMesh)
			{
				FMetaHumanPipelineBuiltData ItemBuiltData;
				ItemBuiltData.SlotName = Item.SlotName;
				ItemBuiltData.DefaultUnpackSubfolder = FString::Format(TEXT("Bodies/{0}"), { PrincipalAsset->GetName() });
				ItemBuiltData.Metadata.Emplace(BodyBuildOutput.BodyMesh, ItemBuiltData.DefaultUnpackSubfolder, FString::Format(TEXT("SKM_{0}"), { PrincipalAsset->GetName() }));

				// Note that BodyBuildOutput can't be accessed after this point, due to the MoveTemp
				ItemBuiltData.BuildOutput = MoveTemp(ItemBuildOutput);

				BuiltData->PaletteBuiltData.ItemBuiltData.Edit().Add(ItemPath, MoveTemp(ItemBuiltData));

				if (GeneratedAssets.MergedHeadAndBodyMesh)
				{
					const FMetaHumanCrowdOutfitFitTarget FitTarget
					{
						.BodyCharacter = Character,
						.MergedHeadAndBodyMesh = GeneratedAssets.MergedHeadAndBodyMesh
					};

					Locals.OutfitFitTargets.Add(ItemKey, FitTarget);
				}
			}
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

			FMetaHumanPaletteBuiltData ItemBuiltData;

			const UMetaHumanItemEditorPipeline::FBuildItemParams ItemParams
			{
				.ItemPath = ItemPath,
				.WardrobeItem = Item.WardrobeItem,
				.Quality = Params.Collection->GetQuality(),
				.OuterForGeneratedObjects = Params.OuterForGeneratedAssets,
				.BuildInput = MoveTemp(ItemBuildInput)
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
				.BuildInput = MoveTemp(ItemBuildInput)
			};

			ItemEditorPipeline->BuildItemSynchronous(ItemParams, ItemBuiltData);

			if (ItemBuiltData.ContainsOnlyValidBuildOutputForItem(ItemPath))
			{
				BuiltData->PaletteBuiltData.IntegrateItemBuiltData(ItemPath, Item.SlotName, MoveTemp(ItemBuiltData));
			}
		}
	}

	// Apply post pipeline steps to head meshes
	for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdGroomFitTarget>& HeadGroomFitTarget : Locals.HeadGroomFitTargets)
	{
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

		FMetaHumanCrowdHeadBuildOutput* HeadBuildOutput = HeadItemBuiltData->BuildOutput.GetMutablePtr<FMetaHumanCrowdHeadBuildOutput>();
		if (!HeadBuildOutput)
		{
			continue;
		}

		{
			FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(HeadMesh);

			FMetaHumanCharacterEditorBuild::StripLODsFromMesh(HeadMesh, FaceLODsToKeep);

			if (bGenerateNaniteMeshes)
			{
				UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(HeadMesh);
			}

			UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(HeadMesh);
			UE::MetaHuman::CrowdEditorUtilities::RebindToSkeleton(HeadMesh, TargetSkeleton);
		}

		if (AnimationConfig)
		{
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
