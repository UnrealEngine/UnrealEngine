// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipelineBase.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterPipelineSpecification.h"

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

UScriptStruct* UMetaHumanDefaultPipelineBase::GetAssemblyOutputStruct() const
{
	return FMetaHumanAssemblyOutput::StaticStruct();
}

void UMetaHumanDefaultPipelineBase::AssembleCharacterInstance(
	UMetaHumanCharacterInstance* CharacterInstance,
	const FOnAssemblyComplete& OnComplete) const
{
	check(CharacterInstance);

	UMetaHumanCharacterPalette* Character = CharacterInstance->GetCharacterPalette();
	
	if (!Character
		|| !Character->GetRunningPlatformBuiltData().IsValid())
	{
		// Can't evaluate, as there's no way to return the results
		OnComplete.ExecuteIfBound(FInstancedStruct(), TArray<FMetaHumanGeneratedAssetMetadata>());
		return;
	}

	// All selections are propagated to real slots, so the code below doesn't have to deal with any
	// virtual slots.
	//
	// Code below must use this array instead of CharacterInstance->SlotSelections.
	const TArray<FMetaHumanPipelineSlotSelection> SlotSelections = PropagateVirtualSlotSelections(CharacterInstance->SlotSelections, Specification);

	TMap<FName, FMetaHumanParameterValue> AllParameters = CharacterInstance->InstanceParameters;

	auto OutputParameterDelegate = [&AllParameters](FName Name, const FMetaHumanParameterValue& Value)
	{
		// IMPORTANT: Value.Type is not set because the PMT doesn't know which type column is valid.
		// Users of these parameter values must be aware of this!!
		AllParameters.Add(Name, Value);
	};

	Character->GetRunningPlatformBuiltData().ParameterMappingTable.Evaluate(
		CharacterInstance->InstanceParameters,
		TArray<FMetaHumanParameterMappingInput>(),
		FMetaHumanCompiledParameterMappingTable::FOutputParameterDelegate::CreateLambda(OutputParameterDelegate));

	const FMetaHumanCharacterPaletteBuiltData& BuildOutput = Character->GetRunningPlatformBuiltData();

	FInstancedStruct AssemblyOutput;
	AssemblyOutput.InitializeAs<FMetaHumanAssemblyOutput>();
	FMetaHumanAssemblyOutput& AssemblyStruct = AssemblyOutput.GetMutable<FMetaHumanAssemblyOutput>();

	TArray<FMetaHumanGeneratedAssetMetadata> Metadata;

	// Retrieves the mesh assigned to the given slot and sets it to the given member of the assembly output
	auto AssembleMeshPart = [&BuildOutput, &SlotSelections](
		const FName SlotName,
		TObjectPtr<USkeletalMesh> FMetaHumanAssemblyOutput::* AssemblyOutputMember,
		FMetaHumanAssemblyOutput& AssemblyOutput)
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

	AssembleMeshPart(TEXT("Top"), &FMetaHumanAssemblyOutput::TopMesh, AssemblyStruct);
	AssembleMeshPart(TEXT("Bottom"), &FMetaHumanAssemblyOutput::BottomMesh, AssemblyStruct);
	AssembleMeshPart(TEXT("Shoes"), &FMetaHumanAssemblyOutput::ShoesMesh, AssemblyStruct);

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
		TObjectPtr<UGroomBindingAsset> FMetaHumanAssemblyOutput::* AssemblyOutputBindingMember,
		FMetaHumanAssemblyOutput& AssemblyOutput)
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

	AssembleGroomPart(TEXT("Hair"), &FMetaHumanAssemblyOutput::HairGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Eyebrows"), &FMetaHumanAssemblyOutput::EyebrowsGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Beard"), &FMetaHumanAssemblyOutput::BeardGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Mustache"), &FMetaHumanAssemblyOutput::MustacheGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Eyelashes"), &FMetaHumanAssemblyOutput::EyelashesGroomBinding, AssemblyStruct);
	AssembleGroomPart(TEXT("Peachfuzz"), &FMetaHumanAssemblyOutput::PeachfuzzGroomBinding, AssemblyStruct);

	// Handle Outfits slot
	{
		const FName OutfitsSlotName("Outfits");

		const FMetaHumanPartSlotBuildOutput* SlotBuildOutput = BuildOutput.SlotBuildOutput.Find(OutfitsSlotName);
		if (SlotBuildOutput
			&& SlotBuildOutput->Items.Num() > 0)
		{
			for (const FMetaHumanPipelineSlotSelection& Selection : SlotSelections)
			{
				if (Selection.SlotName != OutfitsSlotName)
				{
					continue;
				}

				const FInstancedStruct* SelectedPart = SlotBuildOutput->Items.Find(Selection.ItemKey);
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

	OnComplete.ExecuteIfBound(MoveTemp(AssemblyOutput), MoveTemp(Metadata));
}

#undef LOCTEXT_NAMESPACE
