// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdPipeline.h"

#include "Item/MetaHumanCrowdCharacterPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCrowdLog.h"
#include "MetaHumanWardrobeItem.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "GroomBindingAsset.h"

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
					.Method = EMetaHumanAssemblyOutputMappingMethod::ArrayProperty,
					.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCrowdAssemblyOutput, Grooms)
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
					.Method = EMetaHumanAssemblyOutputMappingMethod::ArrayProperty,
					.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCrowdAssemblyOutput, Grooms)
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
					.Method = EMetaHumanAssemblyOutputMappingMethod::ArrayProperty,
					.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCrowdAssemblyOutput, Grooms)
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
					.Method = EMetaHumanAssemblyOutputMappingMethod::ArrayProperty,
					.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCrowdAssemblyOutput, Grooms)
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
					.Method = EMetaHumanAssemblyOutputMappingMethod::ArrayProperty,
					.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCrowdAssemblyOutput, Grooms)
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

	// Head
	FMetaHumanPaletteItemKey HeadItemKey;
	if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, HeadSlotName, HeadItemKey))
	{
		const FMetaHumanPaletteItemPath HeadItemPath(HeadItemKey);
		const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(HeadItemPath);

		if (BuildOutputForSlot)
		{
			if (const FMetaHumanCrowdCollectionHeadBuildOutput* HeadBuildOutput = BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCollectionHeadBuildOutput>())
			{
				AssemblyOutput.FaceMesh = HeadBuildOutput->FaceMesh;
				AssemblyOutput.BakedAnimRootProvider = HeadBuildOutput->BakedAnimRootProvider;
			}
		}
	}

	// Body
	FMetaHumanPaletteItemKey BodyItemKey;
	if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, BodySlotName, BodyItemKey))
	{
		const FMetaHumanPaletteItemPath BodyItemPath(BodyItemKey);
		const FMetaHumanPipelineBuiltData* BuildOutputForSlot = BuildOutput.PaletteBuiltData.ItemBuiltData.View().Find(BodyItemPath);

		if (BuildOutputForSlot
			&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdCharacterBuildOutput>())
		{
			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			if (!Params.Collection->TryResolveItemPipeline(BodyItemPath, ItemPipeline))
			{
				ItemPipeline = GetDefault<UMetaHumanCrowdCharacterPipeline>();
			}

			const UMetaHumanItemPipeline::FAssembleItemParams ItemParams
			{
				.BaseItemPath = BodyItemPath,
				.OuterForGeneratedObjects = Params.OuterForGeneratedObjects,
				.ItemBuiltData = BuildOutput.PaletteBuiltData.ItemBuiltData.View().FilterByBasePath(BodyItemPath),
				.Quality = Params.Collection->GetQuality(),
				.AssemblyParameters = Params.AssemblyParameters.FilterByBasePath(BodyItemPath)
			};

			FMetaHumanAssemblyOutput ItemAssemblyOutput;
			ItemPipeline->AssembleItemSynchronous(ItemParams, ItemAssemblyOutput);

			if (const FMetaHumanCrowdCharacterAssemblyOutput* BodyAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdCharacterAssemblyOutput>())
			{
				AssemblyOutput.BodyMesh = BodyAssemblyOutput->BodyMesh;
				AssemblyOutput.bBodyMeshVisible = !CollectionBuildOutput.bBodyGeometryMergedOntoClothing;
				Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
				Result.PostAssemblyParameters.Edit().Append(ItemAssemblyOutput.PostAssemblyParameters.Edit());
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

			if (BuildOutputForSlot
				&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdOutfitBuildOutput>())
			{
				const UMetaHumanItemPipeline* ItemPipeline = nullptr;
				if (!Params.Collection->TryResolveItemPipeline(OutfitItemPath, ItemPipeline))
				{
					ItemPipeline = GetDefault<UMetaHumanCrowdOutfitPipeline>();
				}

				// TODO: Check that slot and item struct types match

				FInstancedStruct ItemAssemblyInput;
				FMetaHumanCrowdOutfitAssemblyInput& OutfitAssemblyInput = ItemAssemblyInput.InitializeAs<FMetaHumanCrowdOutfitAssemblyInput>();
				OutfitAssemblyInput.BodyItem = BodyItemKey;

				const UMetaHumanItemPipeline::FAssembleItemParams ItemParams
				{
					.BaseItemPath = OutfitItemPath,
					.OuterForGeneratedObjects = Params.OuterForGeneratedObjects,
					.ItemBuiltData = BuildOutput.PaletteBuiltData.ItemBuiltData.View().FilterByBasePath(OutfitItemPath),
					.Quality = Params.Collection->GetQuality(),
					.AssemblyInput = ItemAssemblyInput,
					.AssemblyParameters = Params.AssemblyParameters.FilterByBasePath(OutfitItemPath)
				};

				FMetaHumanAssemblyOutput ItemAssemblyOutput;
				ItemPipeline->AssembleItemSynchronous(ItemParams, ItemAssemblyOutput);

				if (const FMetaHumanCrowdOutfitAssemblyOutput* OutfitAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdOutfitAssemblyOutput>())
				{
					FMetaHumanCrowdClothingAssemblyOutput& Clothing = AssemblyOutput.Clothing.AddDefaulted_GetRef();
					Clothing.OutfitMesh = OutfitAssemblyOutput->OutfitMesh;
					Clothing.OverrideMaterials = OutfitAssemblyOutput->MeshComponentOverrideMaterials;
					
					Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
					Result.PostAssemblyParameters.Edit().Append(ItemAssemblyOutput.PostAssemblyParameters.Edit());
					Result.PostAssemblyParameters.Edit().FindOrAdd(OutfitItemPath).PipelineAssemblyOutputArrayIndex = AssemblyOutput.Clothing.Num() - 1;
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

			if (BuildOutputForSlot
				&& BuildOutputForSlot->BuildOutput.GetPtr<FMetaHumanCrowdGroomBuildOutput>())
			{
				const UMetaHumanItemPipeline* ItemPipeline = nullptr;
				if (!Params.Collection->TryResolveItemPipeline(GroomItemPath, ItemPipeline))
				{
					ItemPipeline = GetDefault<UMetaHumanCrowdGroomPipeline>();
				}

				// TODO: Check that slot and item struct types match

				FInstancedStruct ItemAssemblyInput;
				FMetaHumanCrowdGroomAssemblyInput& GroomAssemblyInput = ItemAssemblyInput.InitializeAs<FMetaHumanCrowdGroomAssemblyInput>();
				GroomAssemblyInput.TargetItem = HeadItemKey;

				const UMetaHumanItemPipeline::FAssembleItemParams ItemParams
				{
					.BaseItemPath = GroomItemPath,
					.OuterForGeneratedObjects = Params.OuterForGeneratedObjects,
					.ItemBuiltData = BuildOutput.PaletteBuiltData.ItemBuiltData.View().FilterByBasePath(GroomItemPath),
					.Quality = Params.Collection->GetQuality(),
					.AssemblyInput = ItemAssemblyInput,
					.AssemblyParameters = Params.AssemblyParameters.FilterByBasePath(GroomItemPath)
				};

				FMetaHumanAssemblyOutput ItemAssemblyOutput;
				ItemPipeline->AssembleItemSynchronous(ItemParams, ItemAssemblyOutput);

				if (const FMetaHumanCrowdGroomAssemblyOutput* GroomAssemblyOutput = ItemAssemblyOutput.PipelineAssemblyOutput.GetPtr<FMetaHumanCrowdGroomAssemblyOutput>())
				{
					AssemblyOutput.Grooms.Add(*GroomAssemblyOutput);
					
					Result.Metadata.Append(MoveTemp(ItemAssemblyOutput.Metadata));
					Result.PostAssemblyParameters.Edit().Append(ItemAssemblyOutput.PostAssemblyParameters.Edit());
					Result.PostAssemblyParameters.Edit().FindOrAdd(GroomItemPath).PipelineAssemblyOutputArrayIndex = AssemblyOutput.Grooms.Num() - 1;
				}
			}
		};

	if (!HeadItemKey.IsNull())
	{
		FMetaHumanPaletteItemKey GroomItemKey;

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Hair, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Eyebrows, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Eyelashes, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Beard, GroomItemKey))
		{
			AssembleGroomSlot(GroomItemKey);
		}

		if (UMetaHumanCharacterInstance::TryGetAnySlotSelection(Params.SlotSelections, UE::MetaHuman::CharacterPipelineSlots::Mustache, GroomItemKey))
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

		if (!CollectionOutput->Clothing.IsValidIndex(PAPOutput.PipelineAssemblyOutputArrayIndex))
		{
			UE_LOGFMT(LogMetaHumanCrowd, Error, "GetItemAssemblyOutputValue: PipelineAssemblyOutputArrayIndex out of range");

			return FInstancedStruct();
		}

		const FMetaHumanCrowdClothingAssemblyOutput& ClothingOutput = CollectionOutput->Clothing[PAPOutput.PipelineAssemblyOutputArrayIndex];
			
		FInstancedStruct Result;
		FMetaHumanCrowdOutfitAssemblyOutput& CrowdOutfitOutput = Result.InitializeAs<FMetaHumanCrowdOutfitAssemblyOutput>();
		
		CrowdOutfitOutput.OutfitMesh = ClothingOutput.OutfitMesh;
		CrowdOutfitOutput.MeshComponentOverrideMaterials = ClothingOutput.OverrideMaterials;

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
		check(CollectionOutput->Clothing.IsValidIndex(PAPOutput.PipelineAssemblyOutputArrayIndex));

		FMetaHumanCrowdClothingAssemblyOutput& ClothingOutput = CollectionOutput->Clothing[PAPOutput.PipelineAssemblyOutputArrayIndex];
			
		FMetaHumanCrowdOutfitAssemblyOutput& CrowdOutfitOutput = ItemAssemblyOutput.GetMutable<FMetaHumanCrowdOutfitAssemblyOutput>();
		ClothingOutput.OutfitMesh = CrowdOutfitOutput.OutfitMesh;
		ClothingOutput.OverrideMaterials = MoveTemp(CrowdOutfitOutput.MeshComponentOverrideMaterials);
	}
	else
	{
		// Unhandled slot
		checkNoEntry();
	}
}
