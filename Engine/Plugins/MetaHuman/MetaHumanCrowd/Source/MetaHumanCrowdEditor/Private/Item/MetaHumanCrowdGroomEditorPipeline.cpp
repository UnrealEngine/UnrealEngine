// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdGroomEditorPipeline.h"

#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanWardrobeItem.h"

#include "Logging/StructuredLog.h"
#include "GroomBindingAsset.h"

UMetaHumanCrowdGroomEditorPipeline::UMetaHumanCrowdGroomEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdGroomBuildInput::StaticStruct();
}

void UMetaHumanCrowdGroomEditorPipeline::BuildItem(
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
	if (!BuildInput.GetPtr<FMetaHumanCrowdGroomBuildInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Build input not provided to Crowd Groom pipeline during build");
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const UObject* LoadedAsset = WardrobeItem->PrincipalAsset.LoadSynchronous();
	const UGroomBindingAsset* GroomBinding = Cast<UGroomBindingAsset>(LoadedAsset);
	if (!GroomBinding)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Groom pipeline failed to load Groom {Groom} during build", WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const FMetaHumanCrowdGroomBuildInput& GroomBuildInput = BuildInput.Get<FMetaHumanCrowdGroomBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& GroomBuiltData = BuiltDataResult.ItemBuiltData.Add(ItemPath);
	FMetaHumanCrowdGroomBuildOutput& GroomBuildOutput = GroomBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdGroomBuildOutput>();

	for (const TPair<TSoftObjectPtr<UMetaHumanCharacter>, TObjectPtr<USkeletalMesh>>& Pair : GroomBuildInput.BindingMeshes)
	{
		if (CompatibleHeads.Num() > 0 && !CompatibleHeads.Contains(Pair.Key))
		{
			continue;
		}

		UGroomBindingAsset* CharacterBinding = DuplicateObject<UGroomBindingAsset>(GroomBinding, OuterForGeneratedObjects);
		CharacterBinding->ClearFlags(RF_Public | RF_Standalone);
		GroomBuiltData.Metadata.Emplace(CharacterBinding, TEXT("Grooms"), GroomBinding->GetName());

		GroomBuildOutput.Bindings.Add(CharacterBinding);

		CharacterBinding->SetTargetSkeletalMesh(Pair.Value);

		// Kick off the async binding build for preview builds
		// 
		// Currently there's no reason to wait until this completes, as the 
		// binding asset can still be set on a Groom Component while it's 
		// building. The groom just won't appear on any actors using it until
		// the build is finished.
		CharacterBinding->Build();
	}

	OnComplete.ExecuteIfBound(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdGroomEditorPipeline::GetSpecification() const
{
	return Specification;
}
