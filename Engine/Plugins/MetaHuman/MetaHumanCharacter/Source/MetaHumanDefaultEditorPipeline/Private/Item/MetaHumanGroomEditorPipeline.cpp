// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanGroomEditorPipeline.h"

#include "Item/MetaHumanGroomPipeline.h"
#include "MetaHumanDefaultEditorPipelineLog.h"
#include "MetaHumanWardrobeItem.h"

#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "Logging/StructuredLog.h"

UMetaHumanGroomEditorPipeline::UMetaHumanGroomEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanGroomPipelineBuildInput::StaticStruct();
}

void UMetaHumanGroomEditorPipeline::BuildItem(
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
	if (!BuildInput.GetPtr<FMetaHumanGroomPipelineBuildInput>())
	{
		UE_LOGFMT(LogMetaHumanDefaultEditorPipeline, Error, "Build input not provided to Groom pipeline during build");
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const UObject* LoadedAsset = WardrobeItem->PrincipalAsset.LoadSynchronous();
	const UGroomBindingAsset* GroomBinding = Cast<UGroomBindingAsset>(LoadedAsset);
	if (!GroomBinding)
	{
		UE_LOGFMT(LogMetaHumanDefaultEditorPipeline, Error, "Groom pipeline failed to load groom binding {Binding} during build", WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const FMetaHumanGroomPipelineBuildInput& GroomBuildInput = BuildInput.Get<FMetaHumanGroomPipelineBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& GroomBuiltData = BuiltDataResult.ItemBuiltData.Add(ItemPath);
	FMetaHumanGroomPipelineBuildOutput& GroomBuildOutput = GroomBuiltData.BuildOutput.InitializeAs<FMetaHumanGroomPipelineBuildOutput>();

	for (const TObjectPtr<USkeletalMesh>& Mesh : GroomBuildInput.BindingMeshes)
	{
		if (Mesh)
		{
			// TODO: Read/write build cache here

			UGroomBindingAsset* CharacterBinding = DuplicateObject<UGroomBindingAsset>(GroomBinding, OuterForGeneratedObjects);

			GroomBuiltData.Metadata.Emplace(CharacterBinding, TEXT("Grooms"), GroomBinding->GetName());

			CharacterBinding->SetTargetSkeletalMesh(Mesh);
							
			// Kick off the async binding build.
			//
			// Currently there's no reason to wait until this completes, as the 
			// binding asset can still be set on a Groom Component while it's 
			// building. The groom just won't appear on any actors using it until
			// the build is finished.
			CharacterBinding->Build();

			GroomBuildOutput.Bindings.Add(CharacterBinding);
		}
	}

	OnComplete.ExecuteIfBound(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanGroomEditorPipeline::GetSpecification() const
{
	return Specification;
}
