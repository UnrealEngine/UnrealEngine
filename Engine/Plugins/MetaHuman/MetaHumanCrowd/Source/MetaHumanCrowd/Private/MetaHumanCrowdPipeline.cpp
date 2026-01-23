// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdPipeline.h"

#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanWardrobeItem.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "GroomBindingAsset.h"

const FName UMetaHumanCrowdPipeline::HeadSlotName = TEXT("Head");
const FName UMetaHumanCrowdPipeline::BodySlotName = TEXT("Body");
const FName UMetaHumanCrowdPipeline::OutfitsSlotName = TEXT("Outfits");
const FName UMetaHumanCrowdPipeline::HairSlotName = TEXT("Hair");
const FName UMetaHumanCrowdPipeline::EyebrowsSlotName = TEXT("Eyebrows");
const FName UMetaHumanCrowdPipeline::EyelashesSlotName = TEXT("Eyelashes");
const FName UMetaHumanCrowdPipeline::TopGarmentSlotName = TEXT("Top Garment");
const FName UMetaHumanCrowdPipeline::BottomGarmentSlotName = TEXT("Bottom Garment");
const FName UMetaHumanCrowdPipeline::ShoesSlotName = TEXT("Shoes");

UMetaHumanCrowdPipeline::UMetaHumanCrowdPipeline()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification");
		Specification->AssemblyOutputStruct = FMetaHumanCrowdAssemblyOutput::StaticStruct();

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(HeadSlotName);
			Slot.BuildOutputStruct = FMetaHumanCrowdHeadBuildOutput::StaticStruct();
			Slot.SupportedPrincipalAssetTypes.Add(UMetaHumanCharacter::StaticClass());
			Slot.SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(BodySlotName);
			Slot.BuildOutputStruct = FMetaHumanCrowdBodyBuildOutput::StaticStruct();
			Slot.SupportedPrincipalAssetTypes.Add(UMetaHumanCharacter::StaticClass());
			Slot.SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
		}

		// Outfits
		{
			// Real slot that the pipeline will use
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(OutfitsSlotName);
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
			}

			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(BottomGarmentSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UChaosOutfitAsset::StaticClass());
				Slot.TargetSlot = OutfitsSlotName;
			}

			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(ShoesSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UChaosOutfitAsset::StaticClass());
				Slot.TargetSlot = OutfitsSlotName;
			}
		}

		// Hair
		{
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(HairSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
			}

			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(EyebrowsSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
			}
			
			{
				FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(EyelashesSlotName);
				Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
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

void UMetaHumanCrowdPipeline::AssembleCollection(
	TNotNull<const UMetaHumanCollection*> Collection,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
	const FInstancedStruct& AssemblyInput,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnAssemblyComplete& OnComplete) const
{
	if (!Collection->GetBuiltData(Quality).IsValid())
	{
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}
	
	const FMetaHumanCollectionBuiltData& BuildOutput = Collection->GetBuiltData(Quality);

	FMetaHumanAssemblyOutput Result;
	FMetaHumanCrowdAssemblyOutput& AssemblyOutput = Result.PipelineAssemblyOutput.InitializeAs<FMetaHumanCrowdAssemblyOutput>();

	// Head
	FMetaHumanPaletteItemKey HeadItemKey;
	if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, HeadSlotName, HeadItemKey))
	{
		const FMetaHumanPaletteItemPath HeadItemPath(HeadItemKey);
		const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.Find(HeadItemPath);

		if (BuildOutputForSlot
			&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdHeadBuildOutput>())
		{
			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			if (!Collection->TryResolveItemPipeline(HeadItemPath, ItemPipeline))
			{
				ItemPipeline = GetDefault<UMetaHumanCrowdHeadPipeline>();
			}

			// TODO: Check that slot and item struct types match

			FMetaHumanAssemblyOutput ItemAssemblyOutput;
			ItemPipeline->AssembleItemSynchronous(
				HeadItemPath,
				// Sub-item selections not supported yet
				TArray<FMetaHumanPipelineSlotSelectionData>(),
				BuildOutput.PaletteBuiltData,
				FInstancedStruct(),
				OuterForGeneratedObjects,
				ItemAssemblyOutput);

			if (const FMetaHumanCrowdHeadAssemblyOutput* HeadAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdHeadAssemblyOutput>())
			{
				AssemblyOutput.FaceMesh = HeadAssemblyOutput->HeadMesh;
				Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
				Result.InstanceParameters.Append(MoveTemp(ItemAssemblyOutput.InstanceParameters));
			}
		}
	}
	
	// Body
	FMetaHumanPaletteItemKey BodyItemKey;
	if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, BodySlotName, BodyItemKey))
	{
		const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.Find(FMetaHumanPaletteItemPath(BodyItemKey));

		if (BuildOutputForSlot
			&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdBodyBuildOutput>())
		{
			const FMetaHumanCrowdBodyBuildOutput& BodyOutput = BuildOutputForSlot->BuildOutput.Get<FMetaHumanCrowdBodyBuildOutput>();

			AssemblyOutput.BodyMesh = BodyOutput.BodyMesh;
			//Result.Metadata.Append(PartOutput.GeneratedAssets.Metadata);
		}
	}

	// Outfits
	if (!BodyItemKey.IsNull())
	{
		for (const FMetaHumanPipelineSlotSelectionData& SlotSelection : SlotSelections)
		{
			if (SlotSelection.Selection.SlotName != OutfitsSlotName)
			{
				continue;
			}
		
			const FMetaHumanPaletteItemKey& OutfitItemKey = SlotSelection.Selection.SelectedItem;
			const FMetaHumanPaletteItemPath OutfitItemPath(OutfitItemKey);
			const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.Find(OutfitItemPath);

			if (BuildOutputForSlot
				&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdOutfitBuildOutput>())
			{
				const UMetaHumanItemPipeline* ItemPipeline = nullptr;
				if (!Collection->TryResolveItemPipeline(OutfitItemPath, ItemPipeline))
				{
					ItemPipeline = GetDefault<UMetaHumanCrowdOutfitPipeline>();
				}

				// TODO: Check that slot and item struct types match

				FInstancedStruct ItemAssemblyInput;
				FMetaHumanCrowdOutfitAssemblyInput& OutfitAssemblyInput = ItemAssemblyInput.InitializeAs<FMetaHumanCrowdOutfitAssemblyInput>();
				OutfitAssemblyInput.BodyItem = BodyItemKey;

				FMetaHumanAssemblyOutput ItemAssemblyOutput;
				ItemPipeline->AssembleItemSynchronous(
					OutfitItemPath,
					// Sub-item selections not supported yet
					TArray<FMetaHumanPipelineSlotSelectionData>(),
					BuildOutput.PaletteBuiltData,
					ItemAssemblyInput,
					OuterForGeneratedObjects,
					ItemAssemblyOutput);

				if (const FMetaHumanCrowdOutfitAssemblyOutput* OutfitAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdOutfitAssemblyOutput>())
				{
					FMetaHumanCrowdClothingAssemblyOutput& Clothing = AssemblyOutput.Clothing.AddDefaulted_GetRef();
					Clothing.OutfitMesh = OutfitAssemblyOutput->OutfitMesh;
					Clothing.OverrideMaterials = OutfitAssemblyOutput->MeshComponentOverrideMaterials;
					
					Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
					Result.InstanceParameters.Append(MoveTemp(ItemAssemblyOutput.InstanceParameters));
				}
			}
		}
	}

	// Hair
	auto AssembleGroomSlot = 
		[&BuildOutput, &AssemblyOutput, &Result, Collection, OuterForGeneratedObjects](const FMetaHumanPaletteItemKey& ItemKey)
		{
			const FMetaHumanPaletteItemPath GroomItemPath(ItemKey);
			const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.Find(GroomItemPath);

			if (BuildOutputForSlot
				&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdGroomBuildOutput>())
			{
				const UMetaHumanItemPipeline* ItemPipeline = nullptr;
				if (!Collection->TryResolveItemPipeline(GroomItemPath, ItemPipeline))
				{
					ItemPipeline = GetDefault<UMetaHumanCrowdGroomPipeline>();
				}

				// TODO: Check that slot and item struct types match

				FInstancedStruct ItemAssemblyInput;
				FMetaHumanCrowdGroomAssemblyInput& GroomAssemblyInput = ItemAssemblyInput.InitializeAs<FMetaHumanCrowdGroomAssemblyInput>();
				GroomAssemblyInput.TargetMesh = AssemblyOutput.FaceMesh;

				FMetaHumanAssemblyOutput ItemAssemblyOutput;
				ItemPipeline->AssembleItemSynchronous(
					GroomItemPath,
					// Sub-item selections not supported yet
					TArray<FMetaHumanPipelineSlotSelectionData>(),
					BuildOutput.PaletteBuiltData,
					ItemAssemblyInput,
					OuterForGeneratedObjects,
					ItemAssemblyOutput);

				if (const FMetaHumanCrowdGroomAssemblyOutput* GroomAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdGroomAssemblyOutput>())
				{
					AssemblyOutput.Grooms.Add(*GroomAssemblyOutput);
					
					Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
					Result.InstanceParameters.Append(MoveTemp(ItemAssemblyOutput.InstanceParameters));
				}
			}
		};

	if (AssemblyOutput.FaceMesh)
	{
		FMetaHumanPaletteItemKey GroomItemKey;

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, HairSlotName, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, EyebrowsSlotName, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, EyelashesSlotName, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(Result));
}

bool UMetaHumanCrowdPipeline::AreSlotSelectionsAllowed(
	TNotNull<const UMetaHumanCollection*> Collection,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	TArrayView<const FMetaHumanPipelineSlotSelection> SlotSelections,
	FText& OutDisallowedReason) const
{
	if (!Super::AreSlotSelectionsAllowed(Collection, Quality, SlotSelections, OutDisallowedReason))
	{
		return false;
	}

	// If a head and body are selected, find out if the body is specified in the head's CompatibleBody property
	FMetaHumanPaletteItemKey HeadItemKey;
	FMetaHumanPaletteItemKey BodyItemKey;
	const UMetaHumanItemPipeline* ItemPipeline = nullptr;
	if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, HeadSlotName, HeadItemKey)
		&& UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, BodySlotName, BodyItemKey)
		&& Collection->TryResolveItemPipeline(FMetaHumanPaletteItemPath(HeadItemKey), ItemPipeline)
		&& ItemPipeline->IsA<UMetaHumanCrowdHeadPipeline>())
	{
		const UMetaHumanCrowdHeadPipeline* HeadPipeline = Cast<UMetaHumanCrowdHeadPipeline>(ItemPipeline);

		// If no compatible body is specified, all bodies are assumed compatible
		if (!HeadPipeline->CompatibleBody.IsNull())
		{
			TSoftObjectPtr<UObject> BodyPrincipalAsset;
			FMetaHumanCharacterPaletteItem BodyItem;
			if (Collection->TryFindItem(BodyItemKey, BodyItem)
				&& BodyItem.WardrobeItem)
			{
				BodyPrincipalAsset = BodyItem.WardrobeItem->PrincipalAsset;
			}

			if (!BodyPrincipalAsset.IsNull())
			{
				TSoftObjectPtr<UMetaHumanCharacter> BodyCharacter = TSoftObjectPtr<UMetaHumanCharacter>(BodyPrincipalAsset.ToSoftObjectPath());

				if (HeadPipeline->CompatibleBody != BodyCharacter)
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
