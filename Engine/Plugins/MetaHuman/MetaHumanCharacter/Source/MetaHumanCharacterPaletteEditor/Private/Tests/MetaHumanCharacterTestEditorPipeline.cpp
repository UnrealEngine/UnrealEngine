// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTestEditorPipeline.h"

#include "MetaHumanWardrobeItem.h"
#include "Tests/MetaHumanCharacterTestPipeline.h"

#include "AssetRegistry/AssetData.h"

void UMetaHumanCharacterTestEditorPipeline::BuildCollection(
	TNotNull<const UMetaHumanCollection*> Collection,
	TNotNull<UObject*> OuterForGeneratedAssets,
	const TArray<FMetaHumanPaletteItemPath>& ItemsToExclude,
	const FInstancedStruct& BuildInput,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete) const
{
	// This function and some of the ones below are not used by tests yet, and so don't need an
	// implementation yet. They will be implemented if needed for testing.
	unimplemented();
}

void UMetaHumanCharacterTestEditorPipeline::UnpackCharacterPaletteAssets(UMetaHumanCollection* CharacterPalette, const FOnUnpackComplete& OnComplete) const
{
	unimplemented();
}

TSharedRef<FMetaHumanCharacterPaletteItem> UMetaHumanCharacterTestEditorPipeline::MakePartFromAsset(FName SlotName, const FAssetData& Asset, UObject* OuterForWardrobeItem) const
{
	UMetaHumanWardrobeItem* WardrobeItem = NewObject<UMetaHumanWardrobeItem>(OuterForWardrobeItem);
	WardrobeItem->PrincipalAsset = Asset.GetAsset();

	TSharedRef<FMetaHumanCharacterPaletteItem> Result = MakeShared<FMetaHumanCharacterPaletteItem>();

	Result->WardrobeItem = WardrobeItem;
	Result->SlotName = SlotName;

	return Result;
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCharacterTestEditorPipeline::GetSpecification() const
{
	return GetDefault<UMetaHumanCharacterEditorPipelineSpecification>();
}

TSubclassOf<AActor> UMetaHumanCharacterTestEditorPipeline::GetEditorActorClass() const
{
	unimplemented();
	return nullptr;
}

bool UMetaHumanCharacterTestEditorPipeline::ShouldGenerateCollectionAndInstanceAssets() const
{
	return true;
}

UBlueprint* UMetaHumanCharacterTestEditorPipeline::WriteActorBlueprint(const FString& InBlueprintPath) const
{
	unimplemented();
	return nullptr;
}

bool UMetaHumanCharacterTestEditorPipeline::UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const
{
	unimplemented();
	return false;
}
