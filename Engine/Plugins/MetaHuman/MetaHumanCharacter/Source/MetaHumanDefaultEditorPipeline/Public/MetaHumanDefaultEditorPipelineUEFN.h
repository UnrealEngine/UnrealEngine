// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanDefaultEditorPipelineLegacy.h"

#include "MetaHumanDefaultEditorPipelineUEFN.generated.h"

UCLASS()
class METAHUMANDEFAULTEDITORPIPELINE_API UMetaHumanDefaultEditorPipelineUEFN : public UMetaHumanDefaultEditorPipelineLegacy
{
	GENERATED_BODY()

public:

	UMetaHumanDefaultEditorPipelineUEFN();

	//~Begin UMetaHumanDefaultPipelineLegacy interface
	virtual bool PreBuildCollection(TNotNull<class UMetaHumanCollection*> InCollection, const FString& InCharacterName) override;
	virtual void UnpackCollectionAssets(
		TNotNull<UMetaHumanCollection*> InCharacterPalette, 
		FMetaHumanCollectionBuiltData& InCollectionBuiltData, 
		const FOnUnpackComplete& InOnComplete) const override;

	virtual UBlueprint* WriteActorBlueprint(const FString& InBlueprintPath) const override;
	virtual bool UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const override;
	//~End UMetaHumanDefaultPipelineLegacy interface

public:

	/** File path to the UEFN project where the assembled MetaHuman assets will be exported */
	UPROPERTY(EditAnywhere, DisplayName = "UEFN Project", Category = "Targets", meta = (PipelineDisplay = "Targets"))
	FFilePath UefnProjectFilePath;

protected:

	//~Begin UMetaHumanDefaultPipelineLegacy interface
	virtual bool IsAssetSupported(UObject* InObject) const override;
	virtual TNotNull<USkeleton*> GenerateSkeleton(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets,
												  TNotNull<USkeleton*> InBaseSkeleton,
												  const FString& InTargetFolderName,
												  TNotNull<UObject*> InOuterForGeneratedAssets) const override;
	virtual void OnCommonDependenciesUnpacked(const TMap<const UObject*, UObject*>& InDuplicatedDependencies) const override;
	//~End UMetaHumanDefaultPipelineLegacy interface

private:

	mutable TSharedPtr<class IPlugin> UEFNPlugin;

	mutable FString MountingPoint;
};