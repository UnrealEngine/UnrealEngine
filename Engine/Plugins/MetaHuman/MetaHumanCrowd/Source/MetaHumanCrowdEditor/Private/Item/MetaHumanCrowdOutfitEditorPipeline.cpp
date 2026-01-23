// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"

#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanWardrobeItem.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Dataflow/DataflowObject.h"
#include "Engine/SkeletalMesh.h"

namespace UE::MetaHuman::Private
{
	static const FName OutfitResize_TargetBodyPropertyName("TargetBody");
	static const FName OutfitResize_ResizableOutfitPropertyName("ResizableOutfit");
}

UMetaHumanCrowdOutfitEditorPipeline::UMetaHumanCrowdOutfitEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdOutfitBuildInput::StaticStruct();
}

void UMetaHumanCrowdOutfitEditorPipeline::BuildItem(
	const FMetaHumanPaletteItemPath& ItemPath,
	TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
	const FInstancedStruct& BuildInput,
	TArrayView<const FMetaHumanPinnedSlotSelection> SortedPinnedSlotSelections,
	TArrayView<const FMetaHumanPaletteItemPath> SortedItemsToExclude,
	FMetaHumanPaletteBuildCacheEntry& BuildCache,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnBuildComplete& OnComplete) const
{
	if (!BuildInput.GetPtr<FMetaHumanCrowdOutfitBuildInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Build input not provided to Crowd Outfit pipeline during build");
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const UObject* LoadedAsset = WardrobeItem->PrincipalAsset.LoadSynchronous();
	const UChaosOutfitAsset* OutfitAsset = Cast<UChaosOutfitAsset>(LoadedAsset);
	if (!OutfitAsset)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Outfit pipeline failed to load Outfit {Outfit} during build", WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const FMetaHumanCrowdOutfitBuildInput& OutfitBuildInput = BuildInput.Get<FMetaHumanCrowdOutfitBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& OutfitBuiltData = BuiltDataResult.ItemBuiltData.Add(ItemPath);
	FMetaHumanCrowdOutfitBuildOutput& OutfitBuildOutput = OutfitBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdOutfitBuildOutput>();

	UChaosOutfitAsset* FittedOutfit = NewObject<UChaosOutfitAsset>();
	FittedOutfit->SetDataflow(OutfitResizeDataflowAsset);

	for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget>& Pair : OutfitBuildInput.FitTargets)
	{
		if (CompatibleBodies.Num() > 0 && !CompatibleBodies.Contains(Pair.Value.BodyCharacter))
		{
			// This body isn't supported by this outfit
			continue;
		}

		// Generate fitted Outfit Asset
		{
			FDataflowVariableOverrides& FittedOutfitVariableOverrides = FittedOutfit->GetDataflowInstance().GetVariableOverrides();

			FittedOutfitVariableOverrides.OverrideVariableObject(UE::MetaHuman::Private::OutfitResize_TargetBodyPropertyName, Pair.Value.MergedHeadAndBodyMesh);
			FittedOutfitVariableOverrides.OverrideVariableObject(UE::MetaHuman::Private::OutfitResize_ResizableOutfitPropertyName, OutfitAsset);

			FittedOutfitVariableOverrides.OverrideVariableBool("TransferSkinWeights", true);
			FittedOutfitVariableOverrides.OverrideVariableBool("GenerateLOD0Only", true);
			FittedOutfitVariableOverrides.OverrideVariableBool("StripSimMesh", true);

			FittedOutfit->GetDataflowInstance().UpdateOwnerAsset(true);
		}

		// Convert fitted Outfit to skeletal mesh
		//
		// This step could be skipped for Preview and the fitted Outfit could be used directly. 
		// It's required for Production, as Outfits can't be cooked.
		USkeletalMesh* OutfitMesh = NewObject<USkeletalMesh>(OuterForGeneratedObjects);

		if (FittedOutfit->ExportToSkeletalMesh(*OutfitMesh))
		{
			OutfitMesh->SetSkeleton(Pair.Value.MergedHeadAndBodyMesh->GetSkeleton());
			OutfitBuildOutput.BodyToOutfitMeshMap.Add(Pair.Key, OutfitMesh);
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdOutfitEditorPipeline::GetSpecification() const
{
	return Specification;
}
