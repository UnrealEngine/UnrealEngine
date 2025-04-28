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
	//~End UMetaHumanDefaultPipelineLegacy interface

private:

	/**
	 * Gather dependencies of the generated assets so they can be unpacked in the target folder of the pipeline.
	 * Dependencies are added as metadata in InGeneratedAssets to be unpacked later
	 */
	void UnpackCommonDependencies(const FMetaHumanCharacterGeneratedAssets& InGeneratedAssets, TNotNull<const class UMetaHumanCollection*> InCollection) const;

	void OnCommonDependenciesUnpacked(const TMap<const UObject*, UObject*>& InDuplicatedDependencies) const;

	mutable TSharedPtr<class IPlugin> UEFNPlugin;

	mutable FString MountingPoint;
};