// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdPipeline.h"

#include "Item/MetaHumanCrowdCharacterPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanInstance.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCrowdLog.h"
#include "MetaHumanWardrobeItem.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "GroomBindingAsset.h"

namespace
{
	/** True if InSlotName is one of the groom slots this pipeline aggregates into ActorGrooms/InstancedGrooms. */
	bool IsGroomSlot(const FName InSlotName)
	{
		return InSlotName == UE::MetaHuman::CharacterPipelineSlots::Hair
			|| InSlotName == UE::MetaHuman::CharacterPipelineSlots::Eyebrows
			|| InSlotName == UE::MetaHuman::CharacterPipelineSlots::Eyelashes
			|| InSlotName == UE::MetaHuman::CharacterPipelineSlots::Beard
			|| InSlotName == UE::MetaHuman::CharacterPipelineSlots::Mustache;
	}
}

const FName UMetaHumanCrowdPipeline::HeadSlotName = TEXT("Head");
const FName UMetaHumanCrowdPipeline::BodySlotName = TEXT("Body");
const FName UMetaHumanCrowdPipeline::OutfitsSlotName = TEXT("Outfits");
const FName UMetaHumanCrowdPipeline::TopGarmentSlotName = TEXT("Top Garment");
const FName UMetaHumanCrowdPipeline::BottomGarmentSlotName = TEXT("Bottom Garment");
const FName UMetaHumanCrowdPipeline::ShoesSlotName = TEXT("Shoes");

UMetaHumanCrowdPipeline::UMetaHumanCrowdPipeline()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification", /*bTransient*/ true);
		Specification->AssemblyOutputStruct = FMetaHumanCrowdAssemblyOutput::StaticStruct();
		Specification->BuildOutputStruct = FMetaHumanCrowdCollectionBuildOutput::StaticStruct();

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(HeadSlotName);
			Slot.BuildOutputStruct = FMetaHumanCrowdCharacterBuildOutput::StaticStruct();
			Slot.SupportedPrincipalAssetTypes.Add(UMetaHumanCharacter::StaticClass());
			Slot.SlotColor = FLinearColor(0.9f, 0.45f, 0.25f); // Warm orange
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(BodySlotName);
			Slot.BuildOutputStruct = FMetaHumanCrowdCharacterBuildOutput::StaticStruct();
			Slot.AssemblyOutputStruct = FMetaHumanCrowdCharacterAssemblyOutput::StaticStruct();
			Slot.SupportedPrincipalAssetTypes.Add(UMetaHumanCharacter::StaticClass());
			Slot.SlotColor = FLinearColor(0.85f, 0.7f, 0.55f); // Skin/tan
		}

		// Outfits
		{
			// Real slot that the pipeline will use
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(OutfitsSlotName);
				Slot.AssemblyOutputStruct = FMetaHumanCrowdOutfitAssemblyOutput::StaticStruct();
				Slot.AssemblyOutputMapping = FMetaHumanAssemblyOutputMapping
				{
					.Method = EMetaHumanAssemblyOutputMappingMethod::CustomValue
				};
				Slot.BuildOutputStruct = FMetaHumanCrowdOutfitBuildOutput::StaticStruct();
				// TODO: This should be on the editor pipeline, to support pipelines that transform an asset into another type at build time
				Slot.SupportedPrincipalAssetTypes.Add(UChaosOutfitAsset::StaticClass());

				Slot.bVisibleToUser = false;
				Slot.bAllowsMultipleSelection = true;
			}

			// Virtual slots to allow single-select UI for these garments
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(TopGarmentSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UChaosOutfitAsset::StaticClass());
				Slot.TargetSlot = OutfitsSlotName;
				Slot.SlotColor = FLinearColor(0.3f, 0.5f, 0.85f); // Blue
			}

			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(BottomGarmentSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UChaosOutfitAsset::StaticClass());
				Slot.TargetSlot = OutfitsSlotName;
				Slot.SlotColor = FLinearColor(0.25f, 0.7f, 0.65f); // Teal
			}

			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(ShoesSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UChaosOutfitAsset::StaticClass());
				Slot.TargetSlot = OutfitsSlotName;
				Slot.SlotColor = FLinearColor(0.55f, 0.45f, 0.3f); // Brown
			}
		}

		// Groom
		{
			// Hair
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(UE::MetaHuman::CharacterPipelineSlots::Hair);
				Slot.AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
				Slot.AssemblyOutputMapping = FMetaHumanAssemblyOutputMapping
				{
					.Method = EMetaHumanAssemblyOutputMappingMethod::CustomValue
				};
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
				Slot.SlotColor = FLinearColor(0.45f, 0.25f, 0.7f); // Purple
			}

			// Eyebrows
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(UE::MetaHuman::CharacterPipelineSlots::Eyebrows);
				Slot.AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
				Slot.AssemblyOutputMapping = FMetaHumanAssemblyOutputMapping
				{
					.Method = EMetaHumanAssemblyOutputMappingMethod::CustomValue
				};
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
				Slot.SlotColor = FLinearColor(0.6f, 0.4f, 0.25f); // Brown-orange
			}
			
			// Eyelashes
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(UE::MetaHuman::CharacterPipelineSlots::Eyelashes);
				Slot.AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
				Slot.AssemblyOutputMapping = FMetaHumanAssemblyOutputMapping
				{
					.Method = EMetaHumanAssemblyOutputMappingMethod::CustomValue
				};
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
				Slot.SlotColor = FLinearColor(0.5f, 0.5f, 0.5f); // Grey
			}

			// Beard
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(UE::MetaHuman::CharacterPipelineSlots::Beard);
				Slot.AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
				Slot.AssemblyOutputMapping = FMetaHumanAssemblyOutputMapping
				{
					.Method = EMetaHumanAssemblyOutputMappingMethod::CustomValue
				};
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
				Slot.SlotColor = FLinearColor(0.65f, 0.35f, 0.35f); // Muted red
			}

			// Mustache
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(UE::MetaHuman::CharacterPipelineSlots::Mustache);
				Slot.AssemblyOutputStruct = FMetaHumanCrowdGroomAssemblyOutput::StaticStruct();
				Slot.AssemblyOutputMapping = FMetaHumanAssemblyOutputMapping
				{
					.Method = EMetaHumanAssemblyOutputMappingMethod::CustomValue
				};
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
				Slot.SlotColor = FLinearColor(0.4f, 0.55f, 0.35f); // Olive green
			}
		}
	}
}

#if WITH_EDITOR
void UMetaHumanCrowdPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCollectionEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanCrowdEditor.MetaHumanCrowdEditorPipeline")));
	const TSubclassOf<UMetaHumanCollectionEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCollectionEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanCollectionEditorPipeline* UMetaHumanCrowdPipeline::GetEditorPipeline() const
{
	return EditorPipeline;
}

UMetaHumanCollectionEditorPipeline* UMetaHumanCrowdPipeline::GetMutableEditorPipeline()
{
	return EditorPipeline;
}
#endif // WITH_EDITOR

void UMetaHumanCrowdPipeline::AssembleCollection(const FAssembleCollectionParams& Params, const FOnAssemblyComplete& OnComplete) const
{
	if (!Params.Collection->GetBuiltData().IsValid())
	{
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}
	
	const FMetaHumanCollectionBuiltData& BuildOutput = Params.Collection->GetBuiltData();

	// The Collection's own build output. Defaulted if not present.
	FMetaHumanCrowdCollectionBuildOutput CollectionBuildOutput;
	{
		if (const FMetaHumanPipelineBuiltData* CollectionBuildData = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(FMetaHumanPaletteItemPath()))
		{
			if (const FMetaHumanCrowdCollectionBuildOutput* CollectionBuildOutputPtr = CollectionBuildData->BuildOutput.GetPtr<FMetaHumanCrowdCollectionBuildOutput>())
			{
				CollectionBuildOutput = *CollectionBuildOutputPtr;
			}
		}
	}

	FMetaHumanAssemblyOutput Result;
	FMetaHumanCrowdAssemblyOutput& AssemblyOutput = Result.PipelineAssemblyOutput.InitializeAs<FMetaHumanCrowdAssemblyOutput>();

	AssemblyOutput.AnimBPAnimations = CollectionBuildOutput.SharedAnimBPAnimations;

	// Head
	FMetaHumanPaletteItemKey HeadItemKey;
	if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, HeadSlotName, HeadItemKey))
	{
		const FMetaHumanPaletteItemPath HeadItemPath(HeadItemKey);
		const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(HeadItemPath);

		if (BuildOutputForSlot)
		{
			if (const FMetaHumanCrowdCollectionHeadBuildOutput* HeadBuildOutput = BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCollectionHeadBuildOutput>())
			{
				AssemblyOutput.ActorFaceMesh = HeadBuildOutput->ActorFaceMesh;
				AssemblyOutput.InstancedFaceMesh = HeadBuildOutput->InstancedFaceMesh;
				AssemblyOutput.InstancedFaceMeshTransformProvider = HeadBuildOutput->InstancedFaceMeshTransformProvider;
				AssemblyOutput.BakedAnimRootProvider = HeadBuildOutput->BakedAnimRootProvider;
			}
		}
	}

	// Body
	FMetaHumanPaletteItemKey BodyItemKey;
	if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, BodySlotName, BodyItemKey))
	{
		const FMetaHumanPaletteItemPath BodyItemPath(BodyItemKey);
		const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(BodyItemPath);

		if (BuildOutputForSlot)
		{
			if (const FMetaHumanCrowdCollectionBodyBuildOutput* BodyBuildOutput = BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCollectionBodyBuildOutput>())
			{
				AssemblyOutput.ActorBodyMesh = BodyBuildOutput->ActorBodyMesh;
				// Note that this will be nullptr if bBodyGeometryMergedOntoClothing is true
				AssemblyOutput.InstancedBodyMesh = BodyBuildOutput->InstancedBodyMesh;
				AssemblyOutput.InstancedBodyMeshTransformProvider = BodyBuildOutput->InstancedBodyMeshTransformProvider;
				AssemblyOutput.bIsBodyMeshVisible = !CollectionBuildOutput.bBodyGeometryMergedOntoClothing;
			}
		}
	}

	// Outfits
	if (!BodyItemKey.IsNull())
	{
		for (const FMetaHumanPipelineSlotSelectionData& SlotSelection : Params.SlotSelections)
		{
			if (SlotSelection.Selection.SlotName != OutfitsSlotName)
			{
				continue;
			}
		
			const FMetaHumanPaletteItemKey& OutfitItemKey = SlotSelection.Selection.SelectedItem;
			const FMetaHumanPaletteItemPath OutfitItemPath(OutfitItemKey);
			const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(OutfitItemPath);

			if (BuildOutputForSlot)
			{
				const FMetaHumanCrowdCollectionOutfitBuildOutput* CollectionOutfitBuildOutput = BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCollectionOutfitBuildOutput>();
				if (!CollectionOutfitBuildOutput)
				{
					continue;
				}

				const UMetaHumanItemPipeline* ItemPipeline = nullptr;
				if (!Params.Collection->TryResolveItemPipeline(OutfitItemPath, ItemPipeline))
				{
					ItemPipeline = GetDefault<UMetaHumanCrowdOutfitPipeline>();
				}

				FInstancedStruct ItemAssemblyInput;
				FMetaHumanCrowdOutfitAssemblyInput& OutfitAssemblyInput = ItemAssemblyInput.InitializeAs<FMetaHumanCrowdOutfitAssemblyInput>();
				OutfitAssemblyInput.BodyItem = BodyItemKey;

				// Reconstruct a minimal item-level build output for AssembleItem.
				//
				// The item pipeline only reads the Materials array on the geometry bundle;
				// everything else can remain empty. The final actor mesh carries the
				// authoritative slot-name-keyed materials produced by the build, so we source
				// them from there.
				const TObjectPtr<USkeletalMesh>* ActorMeshPtr = CollectionOutfitBuildOutput->BodyToActorOutfitMeshMap.Find(BodyItemKey);
				USkeletalMesh* ActorMesh = (ActorMeshPtr && *ActorMeshPtr) ? ActorMeshPtr->Get() : nullptr;
				if (!ActorMesh)
				{
					// No renderable actor mesh for this body -- nothing to assemble against.
					continue;
				}

				FMetaHumanPaletteBuiltData ItemBuiltDataForAssemble;
				FMetaHumanPipelineBuiltData& ReconstructedPipelineBuiltData = ItemBuiltDataForAssemble.ItemBuiltData.Edit().Add(OutfitItemPath);
				ReconstructedPipelineBuiltData.SlotName = BuildOutputForSlot->SlotName;
				FMetaHumanCrowdOutfitBuildOutput& ReconstructedOutput = ReconstructedPipelineBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdOutfitBuildOutput>();
				FMetaHumanCrowdMeshGeometryBundle& ReconstructedBundle = ReconstructedOutput.BodyToOutfitGeometryMap.Add(BodyItemKey);
				ReconstructedBundle.Materials = ActorMesh->GetMaterials();

				const UMetaHumanItemPipeline::FAssembleItemParams ItemParams
				{
					.BaseItemPath = OutfitItemPath,
					.OuterForGeneratedObjects = Params.OuterForGeneratedObjects,
					.ItemBuiltData = ItemBuiltDataForAssemble.ItemBuiltData.View(),
					.Quality = Params.Collection->GetQuality(),
					.AssemblyInput = ItemAssemblyInput,
					.AssemblyParameters = Params.AssemblyParameters.FilterByBasePath(OutfitItemPath)
				};

				FMetaHumanAssemblyOutput ItemAssemblyOutput;
				ItemPipeline->AssembleItemSynchronous(ItemParams, ItemAssemblyOutput);

				if (const FMetaHumanCrowdOutfitAssemblyOutput* OutfitAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdOutfitAssemblyOutput>())
				{
					// Actor clothing: mesh from collection build output, MID overrides from item assembly
					FMetaHumanCrowdActorClothingAssemblyOutput& ActorClothing = AssemblyOutput.ActorClothing.AddDefaulted_GetRef();
					ActorClothing.OutfitMesh = ActorMesh;
					ActorClothing.OverrideMaterials = OutfitAssemblyOutput->MeshComponentOverrideMaterials;

					// Instanced clothing: mesh from collection build output, custom data from item assembly
					FMetaHumanCrowdInstancedClothingAssemblyOutput& InstancedClothing = AssemblyOutput.InstancedClothing.AddDefaulted_GetRef();
					const TObjectPtr<USkeletalMesh>* InstancedMesh = CollectionOutfitBuildOutput->BodyToInstancedOutfitMeshMap.Find(BodyItemKey);
					InstancedClothing.OutfitMesh = InstancedMesh ? *InstancedMesh : nullptr;
					if (const TObjectPtr<UAnimSequenceTransformProviderData>* InstancedProvider = CollectionOutfitBuildOutput->BodyToInstancedOutfitTransformProviderMap.Find(BodyItemKey))
					{
						InstancedClothing.TransformProvider = *InstancedProvider;
					}
					InstancedClothing.InstancedMaterialData = OutfitAssemblyOutput->InstancedMaterialData;
					InstancedClothing.InstancedMeshCustomDataFloats = OutfitAssemblyOutput->InstancedMeshCustomDataFloats;
					
					Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
					Result.PostAssemblyParameters.Edit().Append(ItemAssemblyOutput.PostAssemblyParameters.Edit());
					Result.PostAssemblyParameters.Edit().FindOrAdd(OutfitItemPath).PipelineAssemblyOutputArrayIndex = AssemblyOutput.ActorClothing.Num() - 1;
				}
			}
		}
	}

	// Hair
	auto AssembleGroomSlot = 
		[&BuildOutput, &AssemblyOutput, &Result, &Params, &HeadItemKey](const FMetaHumanPaletteItemKey& ItemKey)
		{
			const FMetaHumanPaletteItemPath GroomItemPath(ItemKey);
			const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(GroomItemPath);

			if (BuildOutputForSlot)
			{
				const FMetaHumanCrowdCollectionGroomBuildOutput* CollectionGroomBuildOutput = BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCollectionGroomBuildOutput>();
				if (!CollectionGroomBuildOutput)
				{
					return;
				}

				const UMetaHumanItemPipeline* ItemPipeline = nullptr;
				if (!Params.Collection->TryResolveItemPipeline(GroomItemPath, ItemPipeline))
				{
					ItemPipeline = GetDefault<UMetaHumanCrowdGroomPipeline>();
				}

				FInstancedStruct ItemAssemblyInput;
				FMetaHumanCrowdGroomAssemblyInput& GroomAssemblyInput = ItemAssemblyInput.InitializeAs<FMetaHumanCrowdGroomAssemblyInput>();
				GroomAssemblyInput.TargetItem = HeadItemKey;

				// Reconstruct a minimal item-level build output for AssembleItem. Only the Materials
				// array on the geometry bundle is read; we source it from the final actor card
				// mesh, which carries the authoritative slot-name-keyed materials produced by the
				// build.
				const TObjectPtr<USkeletalMesh>* ActorMeshPtr = CollectionGroomBuildOutput->ItemToActorGroomMeshMap.Find(HeadItemKey);
				USkeletalMesh* ActorMesh = (ActorMeshPtr && *ActorMeshPtr) ? ActorMeshPtr->Get() : nullptr;
				if (!ActorMesh)
				{
					// No renderable actor groom mesh for this head -- nothing to assemble against.
					return;
				}

				FMetaHumanPaletteBuiltData ItemBuiltDataForAssemble;
				FMetaHumanPipelineBuiltData& ReconstructedPipelineBuiltData = ItemBuiltDataForAssemble.ItemBuiltData.Edit().Add(GroomItemPath);
				ReconstructedPipelineBuiltData.SlotName = BuildOutputForSlot->SlotName;
				FMetaHumanCrowdGroomBuildOutput& ReconstructedOutput = ReconstructedPipelineBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdGroomBuildOutput>();
				FMetaHumanCrowdMeshGeometryBundle& ReconstructedActorBundle = ReconstructedOutput.ItemToGroomGeometryMap.Add(HeadItemKey);
				ReconstructedActorBundle.Materials = ActorMesh->GetMaterials();

				// Also populate the instanced variant so AssembleItem can build instanced MIDs from the ISKM's MICs
				const TObjectPtr<USkeletalMesh>* InstancedMeshPtr = CollectionGroomBuildOutput->ItemToInstancedGroomMeshMap.Find(HeadItemKey);

				if (InstancedMeshPtr && *InstancedMeshPtr)
				{
					FMetaHumanCrowdGroomMaterialOverride& ReconstructedInstancedOverride = ReconstructedOutput.InstancedMaterialOverrides.Add(HeadItemKey);
					ReconstructedInstancedOverride.Materials = InstancedMeshPtr->Get()->GetMaterials();
				}

				const UMetaHumanItemPipeline::FAssembleItemParams ItemParams
				{
					.BaseItemPath = GroomItemPath,
					.OuterForGeneratedObjects = Params.OuterForGeneratedObjects,
					.ItemBuiltData = ItemBuiltDataForAssemble.ItemBuiltData.View(),
					.Quality = Params.Collection->GetQuality(),
					.AssemblyInput = ItemAssemblyInput,
					.AssemblyParameters = Params.AssemblyParameters.FilterByBasePath(GroomItemPath)
				};

				FMetaHumanAssemblyOutput ItemAssemblyOutput;
				ItemPipeline->AssembleItemSynchronous(ItemParams, ItemAssemblyOutput);

				if (const FMetaHumanCrowdGroomAssemblyOutput* GroomAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdGroomAssemblyOutput>())
				{
					// Actor groom
					FMetaHumanCrowdActorGroomAssemblyOutput& ActorGroom = AssemblyOutput.ActorGrooms.AddDefaulted_GetRef();
					ActorGroom.CardsMesh = ActorMesh;
					ActorGroom.OverrideMaterials = GroomAssemblyOutput->OverrideMaterials;

					// Instanced groom
					FMetaHumanCrowdInstancedGroomAssemblyOutput& InstancedGroom = AssemblyOutput.InstancedGrooms.AddDefaulted_GetRef();
					const TObjectPtr<USkeletalMesh>* InstancedMesh = CollectionGroomBuildOutput->ItemToInstancedGroomMeshMap.Find(HeadItemKey);
					InstancedGroom.CardsMesh = InstancedMesh ? *InstancedMesh : nullptr;
					if (const TObjectPtr<UAnimSequenceTransformProviderData>* InstancedProvider = CollectionGroomBuildOutput->ItemToInstancedGroomTransformProviderMap.Find(HeadItemKey))
					{
						InstancedGroom.TransformProvider = *InstancedProvider;
					}
					InstancedGroom.InstancedMaterialData = GroomAssemblyOutput->InstancedMaterialData;
					InstancedGroom.InstancedMeshCustomDataFloats = GroomAssemblyOutput->InstancedMeshCustomDataFloats;
					
					Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
					Result.PostAssemblyParameters.Edit().Append(ItemAssemblyOutput.PostAssemblyParameters.Edit());
					Result.PostAssemblyParameters.Edit().FindOrAdd(GroomItemPath).PipelineAssemblyOutputArrayIndex = AssemblyOutput.ActorGrooms.Num() - 1;
				}
			}
		};

	if (!HeadItemKey.IsNull())
	{
		FMetaHumanPaletteItemKey GroomItemKey;

		if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Hair, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Eyebrows, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Eyelashes, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Beard, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Mustache, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(Result));
}

bool UMetaHumanCrowdPipeline::AreSlotSelectionsAllowed(
	TNotNull<const UMetaHumanCollection*> Collection,
	TArrayView<const FMetaHumanPipelineSlotSelection> SlotSelections,
	FText& OutDisallowedReason) const
{
	if (!Super::AreSlotSelectionsAllowed(Collection, SlotSelections, OutDisallowedReason))
	{
		return false;
	}

	// If a head and body are selected, find out if the body is specified in the head's CompatibleBody property
	FMetaHumanPaletteItemKey HeadItemKey;
	FMetaHumanPaletteItemKey BodyItemKey;
	if (UMetaHumanInstance::TryGetAnySlotSelection(SlotSelections, HeadSlotName, HeadItemKey)
		&& UMetaHumanInstance::TryGetAnySlotSelection(SlotSelections, BodySlotName, BodyItemKey))
	{
		if (const FMetaHumanPipelineBuiltData* BuildOutputForSlot = Collection->GetBuiltData().PaletteBuiltData.ItemBuiltData.View().Find(FMetaHumanPaletteItemPath(HeadItemKey)))
		{
			if (const FMetaHumanCrowdCollectionHeadBuildOutput* HeadBuildOutput = BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCollectionHeadBuildOutput>())
			{
				if (!HeadBuildOutput->CompatibleBody.IsNull() && HeadBuildOutput->CompatibleBody != BodyItemKey)
				{
					// The selected head is not compatible with the selected body
					return false;
				}
			}
		}
	}

	return true;
}

const UMetaHumanItemPipeline* UMetaHumanCrowdPipeline::GetFallbackItemPipelineForAssetType(const TSoftClassPtr<UObject>& InAssetClass) const
{
	return nullptr;
}

TSubclassOf<AActor> UMetaHumanCrowdPipeline::GetActorClass() const
{
	return ActorClass;
}

FInstancedStruct UMetaHumanCrowdPipeline::GetItemAssemblyOutputValue(
	TNotNull<const UMetaHumanCollection*> Collection,
	const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
	const FMetaHumanPaletteItemPath& TargetItemPath,
	const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
	const FInstancedStruct& InCollectionAssemblyOutput) const
{
	// This should only be called for slots marked CustomValue
	check(Collection->GetBuiltData().IsValid());
	check(InCollectionAssemblyOutput.IsValid());
	check(!TargetItemPath.IsEmpty());

	const FMetaHumanCrowdAssemblyOutput* CollectionOutput = InCollectionAssemblyOutput.GetPtr<FMetaHumanCrowdAssemblyOutput>();
	if (!CollectionOutput)
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "GetItemAssemblyOutputValue: Incompatible collection assembly output");

		return FInstancedStruct();
	}

	const FMetaHumanPaletteItemKey BaseItemKey = TargetItemPath.GetPathEntry(0);
	const FMetaHumanPaletteItemPath BaseItemPath(BaseItemKey);

	FMetaHumanCharacterPaletteItem Item;
	// The given item path is guaranteed by the framework to reference a valid item
	verify(Collection->TryFindItem(BaseItemKey, Item));

	TNotNull<const UMetaHumanCharacterPipelineSpecification*> PipelineSpec = GetSpecification();
	const TOptional<FName> RealSlotName = PipelineSpec->ResolveRealSlotName(Item.SlotName);
	check(RealSlotName.IsSet());

	if (RealSlotName.GetValue() == OutfitsSlotName)
	{
		const FMetaHumanPostAssemblyParameterOutput& PAPOutput = AllPostAssemblyParameters[BaseItemPath];
		if (PAPOutput.PipelineAssemblyOutputArrayIndex == INDEX_NONE)
		{
			UE_LOGFMT(LogMetaHumanCrowd, Error, "GetItemAssemblyOutputValue: PipelineAssemblyOutputArrayIndex not set");

			return FInstancedStruct();
		}

		const int32 ArrayIndex = PAPOutput.PipelineAssemblyOutputArrayIndex;
		if (!CollectionOutput->ActorClothing.IsValidIndex(ArrayIndex))
		{
			UE_LOGFMT(LogMetaHumanCrowd, Error, "GetItemAssemblyOutputValue: PipelineAssemblyOutputArrayIndex out of range");

			return FInstancedStruct();
		}

		FInstancedStruct Result;
		FMetaHumanCrowdOutfitAssemblyOutput& CrowdOutfitOutput = Result.InitializeAs<FMetaHumanCrowdOutfitAssemblyOutput>();
		
		CrowdOutfitOutput.MeshComponentOverrideMaterials = CollectionOutput->ActorClothing[ArrayIndex].OverrideMaterials;
		if (CollectionOutput->InstancedClothing.IsValidIndex(ArrayIndex))
		{
			CrowdOutfitOutput.InstancedMaterialData = CollectionOutput->InstancedClothing[ArrayIndex].InstancedMaterialData;
			CrowdOutfitOutput.InstancedMeshCustomDataFloats = CollectionOutput->InstancedClothing[ArrayIndex].InstancedMeshCustomDataFloats;
		}

		return Result;
	}

	if (IsGroomSlot(RealSlotName.GetValue()))
	{
		const FMetaHumanPostAssemblyParameterOutput& PAPOutput = AllPostAssemblyParameters[BaseItemPath];
		if (PAPOutput.PipelineAssemblyOutputArrayIndex == INDEX_NONE)
		{
			UE_LOGFMT(LogMetaHumanCrowd, Error, "GetItemAssemblyOutputValue: PipelineAssemblyOutputArrayIndex not set");

			return FInstancedStruct();
		}

		const int32 ArrayIndex = PAPOutput.PipelineAssemblyOutputArrayIndex;
		if (!CollectionOutput->ActorGrooms.IsValidIndex(ArrayIndex))
		{
			UE_LOGFMT(LogMetaHumanCrowd, Error, "GetItemAssemblyOutputValue: PipelineAssemblyOutputArrayIndex out of range");

			return FInstancedStruct();
		}

		FInstancedStruct Result;
		FMetaHumanCrowdGroomAssemblyOutput& CrowdGroomOutput = Result.InitializeAs<FMetaHumanCrowdGroomAssemblyOutput>();

		CrowdGroomOutput.OverrideMaterials = CollectionOutput->ActorGrooms[ArrayIndex].OverrideMaterials;
		if (CollectionOutput->InstancedGrooms.IsValidIndex(ArrayIndex))
		{
			CrowdGroomOutput.InstancedMaterialData = CollectionOutput->InstancedGrooms[ArrayIndex].InstancedMaterialData;
			CrowdGroomOutput.InstancedMeshCustomDataFloats = CollectionOutput->InstancedGrooms[ArrayIndex].InstancedMeshCustomDataFloats;
		}

		return Result;
	}

	// Unhandled slot
	checkNoEntry();
	return FInstancedStruct();
}
	
void UMetaHumanCrowdPipeline::SetItemAssemblyOutputValue(
	TNotNull<const UMetaHumanCollection*> Collection,
	const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
	const FMetaHumanPaletteItemPath& TargetItemPath,
	const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
	FInstancedStruct&& ItemAssemblyOutput,
	FInstancedStruct& InOutCollectionAssemblyOutput) const
{
	// This should only be called for slots marked CustomValue
	check(Collection->GetBuiltData().IsValid());
	check(InOutCollectionAssemblyOutput.IsValid());
	check(!TargetItemPath.IsEmpty());

	FMetaHumanCrowdAssemblyOutput* CollectionOutput = InOutCollectionAssemblyOutput.GetMutablePtr<FMetaHumanCrowdAssemblyOutput>();
	if (!CollectionOutput)
	{
		UE_LOGFMT(LogMetaHumanCrowd, Error, "SetItemAssemblyOutputValue: Incompatible collection assembly output");
		return;
	}

	const FMetaHumanPaletteItemKey BaseItemKey = TargetItemPath.GetPathEntry(0);
	const FMetaHumanPaletteItemPath BaseItemPath(BaseItemKey);

	FMetaHumanCharacterPaletteItem Item;
	// The given item path is guaranteed by the framework to reference a valid item
	verify(Collection->TryFindItem(BaseItemKey, Item));

	TNotNull<const UMetaHumanCharacterPipelineSpecification*> PipelineSpec = GetSpecification();
	const TOptional<FName> RealSlotName = PipelineSpec->ResolveRealSlotName(Item.SlotName);
	check(RealSlotName.IsSet());

	if (RealSlotName.GetValue() == OutfitsSlotName)
	{
		const FMetaHumanPostAssemblyParameterOutput& PAPOutput = AllPostAssemblyParameters[BaseItemPath];
		check(PAPOutput.PipelineAssemblyOutputArrayIndex != INDEX_NONE);
		const int32 ArrayIndex = PAPOutput.PipelineAssemblyOutputArrayIndex;
		check(CollectionOutput->ActorClothing.IsValidIndex(ArrayIndex));

		FMetaHumanCrowdOutfitAssemblyOutput& CrowdOutfitOutput = ItemAssemblyOutput.GetMutable<FMetaHumanCrowdOutfitAssemblyOutput>();
		
		// Update actor clothing material overrides
		CollectionOutput->ActorClothing[ArrayIndex].OverrideMaterials = MoveTemp(CrowdOutfitOutput.MeshComponentOverrideMaterials);

		// Update instanced clothing material data
		if (CollectionOutput->InstancedClothing.IsValidIndex(ArrayIndex))
		{
			CollectionOutput->InstancedClothing[ArrayIndex].InstancedMaterialData = MoveTemp(CrowdOutfitOutput.InstancedMaterialData);
			CollectionOutput->InstancedClothing[ArrayIndex].InstancedMeshCustomDataFloats = MoveTemp(CrowdOutfitOutput.InstancedMeshCustomDataFloats);
		}
	}
	else if (IsGroomSlot(RealSlotName.GetValue()))
	{
		const FMetaHumanPostAssemblyParameterOutput& PAPOutput = AllPostAssemblyParameters[BaseItemPath];
		check(PAPOutput.PipelineAssemblyOutputArrayIndex != INDEX_NONE);
		const int32 ArrayIndex = PAPOutput.PipelineAssemblyOutputArrayIndex;
		check(CollectionOutput->ActorGrooms.IsValidIndex(ArrayIndex));

		FMetaHumanCrowdGroomAssemblyOutput& CrowdGroomOutput = ItemAssemblyOutput.GetMutable<FMetaHumanCrowdGroomAssemblyOutput>();

		// Update actor groom material overrides
		CollectionOutput->ActorGrooms[ArrayIndex].OverrideMaterials = MoveTemp(CrowdGroomOutput.OverrideMaterials);

		// Update instanced groom material data
		if (CollectionOutput->InstancedGrooms.IsValidIndex(ArrayIndex))
		{
			CollectionOutput->InstancedGrooms[ArrayIndex].InstancedMaterialData = MoveTemp(CrowdGroomOutput.InstancedMaterialData);
			CollectionOutput->InstancedGrooms[ArrayIndex].InstancedMeshCustomDataFloats = MoveTemp(CrowdGroomOutput.InstancedMeshCustomDataFloats);
		}
	}
	else
	{
		// Unhandled slot
		checkNoEntry();
	}
}
