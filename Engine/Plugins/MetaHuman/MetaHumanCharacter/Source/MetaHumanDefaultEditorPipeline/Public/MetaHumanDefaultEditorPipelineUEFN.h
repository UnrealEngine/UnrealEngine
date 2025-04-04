// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanDefaultEditorPipelineLegacy.h"

#include "MetaHumanDefaultEditorPipelineUEFN.generated.h"

UCLASS()
class METAHUMANDEFAULTEDITORPIPELINE_API UMetaHumanDefaultEditorPipelineUEFN : public UMetaHumanDefaultEditorPipelineLegacy
{
	GENERATED_BODY()

public:

	//~Begin UMetaHumanDefaultPipelineLegacy interface
	virtual void UnpackCharacterPaletteAssets(UMetaHumanCollection* CharacterPalette, const FOnUnpackComplete& OnComplete) const override;
	virtual UBlueprint* WriteActorBlueprint(const FString& InBlueprintPath) const override;
	virtual bool UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const override;
	virtual bool IsAssetSupported(UObject* InObject) const override;
	virtual void OnCommonDependenciesUnpacked(const TMap<const UObject*, UObject*>& InDuplicatedDependencies) const;
	//~End UMetaHumanDefaultPipelineLegacy interface
};