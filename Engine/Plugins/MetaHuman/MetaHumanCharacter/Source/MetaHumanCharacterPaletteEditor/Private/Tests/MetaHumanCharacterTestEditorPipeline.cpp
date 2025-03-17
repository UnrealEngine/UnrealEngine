// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTestEditorPipeline.h"

#include "Tests/MetaHumanCharacterTestPipeline.h"

#include "AssetRegistry/AssetData.h"

void UMetaHumanCharacterTestEditorPipeline::BuildCharacterPaletteForPlatform(
	UMetaHumanCharacterPalette* CharacterPalette,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	const FOnBuildComplete& OnComplete) const
{
	// This function and some of the ones below are not used by tests yet, and so don't need an
	// implementation yet. They will be implemented if needed for testing.
	unimplemented();
}

void UMetaHumanCharacterTestEditorPipeline::UnpackCharacterPaletteAssets(UMetaHumanCharacterPalette* CharacterPalette, const FOnUnpackComplete& OnComplete) const
{
	unimplemented();
}

TSharedRef<FMetaHumanCharacterPaletteItem> UMetaHumanCharacterTestEditorPipeline::MakePartFromAsset(FName SlotName, const FAssetData& Asset) const
{
	TSharedRef<FMetaHumanCharacterPaletteItem> Result = MakeShared<FMetaHumanCharacterPaletteItem>();

	Result->PrincipalAsset = Asset.GetAsset();
	Result->SlotName = SlotName;

	return Result;
}

TSubclassOf<AActor> UMetaHumanCharacterTestEditorPipeline::GetEditorActorClass() const
{
	unimplemented();
	return nullptr;
}

bool UMetaHumanCharacterTestEditorPipeline::ShouldGeneratePaletteAndInstanceAssets() const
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
