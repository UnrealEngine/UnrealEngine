// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTestEditorPipeline.h"

#if WITH_TESTS

#include "MetaHumanCharacterEditorPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanWardrobeItem.h"
#include "Tests/MetaHumanCharacterTestPipeline.h"

#include "AssetRegistry/AssetData.h"

void UMetaHumanCharacterTestEditorPipeline::SetSpecification(UMetaHumanCharacterEditorPipelineSpecification* InSpecification)
{
	Specification = InSpecification;
}

void UMetaHumanCharacterTestEditorPipeline::BuildCollection(const FBuildCollectionParams& Params, const FOnBuildComplete& OnComplete) const
{
	// Populate built data through the normal build callback rather than modifying collection internals.
	TSharedRef<FMetaHumanCollectionBuiltData> BuiltData = MakeShared<FMetaHumanCollectionBuiltData>();
	FMetaHumanPipelineBuiltDataCollectionEditor ItemBuiltData = BuiltData->PaletteBuiltData.ItemBuiltData.Edit();
	ItemBuiltData.Add(FMetaHumanPaletteItemPath()).BuildOutput.InitializeAs<FMetaHumanCharacterTestBuildOutput>();

	for (const FMetaHumanCharacterPaletteItem& Item : Params.Collection->GetItems())
	{
		const FMetaHumanPaletteItemPath ItemPath(Item.GetItemKey());
		if (Params.SortedItemsToExclude.Contains(ItemPath))
		{
			continue;
		}

		FMetaHumanPipelineBuiltData& ItemOutput = ItemBuiltData.Add(ItemPath);
		ItemOutput.SlotName = Item.SlotName;
		ItemOutput.BuildOutput.InitializeAs<FMetaHumanCharacterTestBuildOutput>();
	}

	OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Succeeded, BuiltData);
}

bool UMetaHumanCharacterTestEditorPipeline::CanBuild() const
{
	return true;
}

bool UMetaHumanCharacterTestEditorPipeline::TryUnpackInstanceAssets(
	TNotNull<UMetaHumanInstance*> Instance,
	FInstancedStruct& AssemblyOutput,
	TArray<FMetaHumanGeneratedAssetMetadata>& AssemblyAssetMetadata,
	const FString& TargetFolder) const
{
	unimplemented();
	return false;
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCharacterTestEditorPipeline::GetSpecification() const
{
	return Specification ? Specification.Get() : GetDefault<UMetaHumanCharacterEditorPipelineSpecification>();
}

TSubclassOf<AActor> UMetaHumanCharacterTestEditorPipeline::GetEditorActorClass() const
{
	unimplemented();
	return nullptr;
}

#endif // WITH_TESTS
