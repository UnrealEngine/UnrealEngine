// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterEditorPipeline.h"

#include "MetaHumanCharacterTestEditorPipeline.generated.h"

class UMetaHumanCharacterTestPipeline;

/**
 * A minimal pipeline used for automated tests, similar to a mock.
 */
UCLASS()
class UMetaHumanCharacterTestEditorPipeline : public UMetaHumanCharacterEditorPipeline
{
	GENERATED_BODY()

public:
	// Begin UMetaHumanCharacterEditorPipeline interface
	virtual void BuildCharacterPaletteForPlatform(
		UMetaHumanCharacterPalette* CharacterPalette,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		const FOnBuildComplete& OnComplete) const override;

	virtual void UnpackCharacterPaletteAssets(
		UMetaHumanCharacterPalette* CharacterPalette,
		const FOnUnpackComplete& OnComplete) const override;

	virtual TSharedRef<FMetaHumanCharacterPaletteItem> MakePartFromAsset(FName SlotName, const FAssetData& Asset) const override;

	virtual TSubclassOf<AActor> GetEditorActorClass() const override;

	virtual bool ShouldGeneratePaletteAndInstanceAssets() const override;

	virtual UBlueprint* WriteActorBlueprint(
		const FString& InBlueprintPath) const override;
	
	virtual bool UpdateActorBlueprint(
		const UMetaHumanCharacterInstance* InCharacterInstance,
		UBlueprint* InBlueprint) const override;
	// End UMetaHumanCharacterEditorPipeline interface
};
