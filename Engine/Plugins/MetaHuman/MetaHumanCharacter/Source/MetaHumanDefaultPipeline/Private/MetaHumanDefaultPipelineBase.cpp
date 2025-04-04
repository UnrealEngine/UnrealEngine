// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipelineBase.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"

#include "ChaosClothAsset/ClothAssetBase.h"
#include "Engine/SkeletalMesh.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"

#define LOCTEXT_NAMESPACE "MetaHumanDefaultPipelineBase"

UMetaHumanDefaultPipelineBase::UMetaHumanDefaultPipelineBase()
{
	// Initialize the specification
	{
		Specification = CreateDefaultSubobject<UMetaHumanCharacterPipelineSpecification>("Specification");
		Specification->AssemblyOutputStruct = FMetaHumanDefaultAssemblyOutput::StaticStruct();

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Hair");
			Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Eyebrows");
			Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Beard");
			Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
		}
		
		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Mustache");
			Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
		}
		
		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Eyelashes");
			Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
		}
				
		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Peachfuzz");
			Slot.SupportedPrincipalAssetTypes.Add(UGroomBindingAsset::StaticClass());
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Outfits");
			Slot.SupportedPrincipalAssetTypes.Add(UChaosClothAssetBase::StaticClass());
			// This is hidden for now, since the UI doesn't support multi-select. We may expose it later.
			Slot.bVisibleToUser = false;
			Slot.bAllowsMultipleSelection = true;
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Top Garment");
			Slot.SupportedPrincipalAssetTypes.Add(UChaosClothAssetBase::StaticClass());
			Slot.TargetSlot = "Outfits";
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd("Bottom Garment");
			Slot.SupportedPrincipalAssetTypes.Add(UChaosClothAssetBase::StaticClass());
			Slot.TargetSlot = "Outfits";
		}

		{
			FMetaHumanCharacterPipelineSlot& Slot = Specification->Slots.FindOrAdd(UE::MetaHuman::CharacterPipelineSlots::Character);
			Slot.SupportedPrincipalAssetTypes.Add(UMetaHumanCharacter::StaticClass());
		}
	}
}

void UMetaHumanDefaultPipelineBase::AssembleCollection(
	TNotNull<const UMetaHumanCollection*> Collection,
	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
	const FInstancedStruct& AssemblyInput,
	const FOnAssemblyComplete& OnComplete) const
{
	if (!Collection->GetRunningPlatformBuiltData().IsValid())
	{
		// Can't evaluate, as there's no way to return the results
		OnComplete.ExecuteIfBound(FMetaHumanAssemblyOutput());
		return;
	}

	const FMetaHumanCollectionBuiltData& BuildOutput = Collection->GetRunningPlatformBuiltData();

	FMetaHumanAssemblyOutput AssemblyOutput;
	FMetaHumanDefaultAssemblyOutput& AssemblyStruct = AssemblyOutput.PipelineAssemblyOutput.InitializeAs<FMetaHumanDefaultAssemblyOutput>();

	TArray<FMetaHumanGeneratedAssetMetadata> Metadata;

	// Retrieves the mesh assigned to the given slot and sets it to the given member of the assembly output
	auto AssembleMeshPart = [&BuildOutput, &SlotSelections](
		const FName SlotName,
		TObjectPtr<USkeletalMesh> FMetaHumanDefaultAssemblyOutput::* AssemblyOutputMember,
		FMetaHumanDefaultAssemblyOutput& AssemblyOutput)
	{
		const FMetaHumanPartSlotBuildOutput* SlotBuildOutput = BuildOutput.SlotBuildOutput.Find(SlotName);
		if (SlotBuildOutput
			&& SlotBuildOutput->Items.Num() > 0)
		{
			FMetaHumanPaletteItemKey ItemKey;
			if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, SlotName, ItemKey))
			{
				const FInstancedStruct* SelectedPart = SlotBuildOutput->Items.Find(ItemKey);

				if (SelectedPart
					&& SelectedPart->GetPtr<FMetaHumanMeshPartOutput>())
				{
					AssemblyOutput.*AssemblyOutputMember = SelectedPart->Get<FMetaHumanMeshPartOutput>().Mesh;
				}
			}
		}
	};

	AssembleMeshPart(TEXT("Top"), &FMetaHumanDefaultAssemblyOutput::TopMesh, AssemblyStruct);
	AssembleMeshPart(TEXT("Bottom"), &FMetaHumanDefaultAssemblyOutput::BottomMesh, AssemblyStruct);
	AssembleMeshPart(TEXT("Shoes"), &FMetaHumanDefaultAssemblyOutput::ShoesMesh, AssemblyStruct);

	// Character slot
	FMetaHumanPaletteItemKey SelectedCharacterItem;
	{
		const FName SlotName = UE::MetaHuman::CharacterPipelineSlots::Character;
		const FMetaHumanPartSlotBuildOutput* SlotBuildOutput = BuildOutput.SlotBuildOutput.Find(SlotName);
		if (SlotBuildOutput
			&& SlotBuildOutput->Items.Num() > 0)
		{
			FMetaHumanPaletteItemKey ItemKey;
			if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, SlotName, ItemKey))
			{
				SelectedCharacterItem = ItemKey;
				const FInstancedStruct* SelectedPart = SlotBuildOutput->Items.Find(ItemKey);

				if (SelectedPart
					&& SelectedPart->GetPtr<FMetaHumanCharacterPartOutput>())
				{
					const FMetaHumanCharacterPartOutput& PartOutput = SelectedPart->Get<FMetaHumanCharacterPartOutput>();

					AssemblyStruct.FaceMesh = PartOutput.GeneratedAssets.FaceMesh;
					AssemblyStruct.BodyMesh = PartOutput.GeneratedAssets.BodyMesh;
					Metadata.Append(PartOutput.GeneratedAssets.Metadata);
				}
			}
		}
	}

	// Same as AssembleMeshPart but for grooms
	auto AssembleGroomPart = [&BuildOutput, &SlotSelections, SelectedCharacterItem](
		const FName SlotName,
		TObjectPtr<UGroomBindingAsset> FMetaHumanDefaultAssemblyOutput::* AssemblyOutputBindingMember,
		FMetaHumanDefaultAssemblyOutput& AssemblyOutput)
	{
		const FMetaHumanPartSlotBuildOutput* SlotBuildOutput = BuildOutput.SlotBuildOutput.Find(SlotName);
		if (SlotBuildOutput
			&& SlotBuildOutput->Items.Num() > 0)
		{
			TOptional<FMetaHumanPaletteItemKey> ItemName;

			FMetaHumanPaletteItemKey ItemKey;
			if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(SlotSelections, SlotName, ItemKey))
			{
				if (!SlotBuildOutput->Items.Contains(ItemKey))
				{
					// The item that was selected for this slot on the Character Instance isn't in 
					// the Palette's build output.
					return;
				}

				const FInstancedStruct& SelectedPart = SlotBuildOutput->Items.FindChecked(ItemKey);

				if (SelectedPart.GetPtr<FMetaHumanGroomPartOutput>())
				{
					const TMap<FMetaHumanPaletteItemKey, TObjectPtr<UGroomBindingAsset>>& CharacterGroomBindings = SelectedPart.Get<FMetaHumanGroomPartOutput>().CharacterGroomBindings;
					const TObjectPtr<UGroomBindingAsset>* GroomBindingPtr = CharacterGroomBindings.Find(SelectedCharacterItem);

					// The groom binding for this character should have been created when the palette was built
					if (ensure(GroomBindingPtr))
					{
						TObjectPtr<UGroomBindingAsset> GroomBinding = *GroomBindingPtr;

						AssemblyOutput.*AssemblyOutputBindingMember = GroomBinding;
					}
				}
			}
		}
	};

	AssembleGroomPart(TEXT("Hair"), &FMetaHumanDefaultAssemblyOutput::HairGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Eyebrows"), &FMetaHumanDefaultAssemblyOutput::EyebrowsGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Beard"), &FMetaHumanDefaultAssemblyOutput::BeardGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Mustache"), &FMetaHumanDefaultAssemblyOutput::MustacheGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Eyelashes"), &FMetaHumanDefaultAssemblyOutput::EyelashesGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Peachfuzz"), &FMetaHumanDefaultAssemblyOutput::PeachfuzzGroomBinding, AssemblyStruct);

	// Handle Outfits slot
	{
		const FName OutfitsSlotName("Outfits");

		const FMetaHumanPartSlotBuildOutput* SlotBuildOutput = BuildOutput.SlotBuildOutput.Find(OutfitsSlotName);
		if (SlotBuildOutput
			&& SlotBuildOutput->Items.Num() > 0)
		{
			for (const FMetaHumanPipelineSlotSelectionData& SelectionData : SlotSelections)
			{
				if (SelectionData.Selection.SlotName != OutfitsSlotName)
				{
					continue;
				}

				const FInstancedStruct* SelectedPart = SlotBuildOutput->Items.Find(SelectionData.Selection.SelectedItem);
				if (SelectedPart
					&& SelectedPart->GetPtr<FMetaHumanClothPartOutput>())
				{
					const FMetaHumanClothPartOutput& ClothBuildOutput = SelectedPart->Get<FMetaHumanClothPartOutput>();

					const TObjectPtr<UChaosClothAssetBase>* FittedClothPtr = ClothBuildOutput.CharacterFittedCloth.Find(SelectedCharacterItem);

					// The fitted cloth for this character should have been created when the palette was built
					if (ensure(FittedClothPtr))
					{
						TObjectPtr<UChaosClothAssetBase> FittedCloth = *FittedClothPtr;

						AssemblyStruct.ClothAssets.Add(FittedCloth);
					}
				}
			}
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput));
}

#undef LOCTEXT_NAMESPACE
