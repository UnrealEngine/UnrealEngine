// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangeImportTestStepBase.h"
#include "Templates/SubclassOf.h"
#include "InterchangeImportTestStepReimport.generated.h"

class UInterchangePipelineBase;
struct FInterchangeTestFunction;

UCLASS(BlueprintType, Meta = (DisplayName = "Reimport a file"))
class INTERCHANGETESTS_API UInterchangeImportTestStepReimport : public UInterchangeImportTestStepBase
{
	GENERATED_BODY()

public:
	/** The source file to import (path relative to the json script). */
	UPROPERTY(EditAnywhere, Category = General)
	FFilePath SourceFileToReimport;

	/** Whether the import should use the override pipeline stack */
	UPROPERTY(EditAnywhere, Category = General)
	bool bUseOverridePipelineStack = false;

	/** The pipeline stack to use when re-importing (an empty array will use the original import pipelines) */
	UPROPERTY(EditAnywhere, Instanced, Category = General, meta = (DisplayName = "Override Pipeline Stack", EditCondition = "bUseOverridePipelineStack"))
	TArray<TObjectPtr<UInterchangePipelineBase>> PipelineStack;

	/** The type of the asset to reimport. If only one such asset was imported, this is unambiguous. */
	UPROPERTY(EditAnywhere, Category = General)
	TSubclassOf<UObject> AssetTypeToReimport;

	/** If there were multiple assets of the above type imported, specify the concrete name here. */
	UPROPERTY(EditAnywhere, Category = General)
	FString AssetNameToReimport;

	/** Determines whether imported assets should be saved and freshly reloaded after import. */
	UPROPERTY(EditAnywhere, Category = General)
	bool bSaveThenReloadImportedAssets = true;

public:
	// UInterchangeImportTestStepBase interface
	virtual TTuple<UE::Interchange::FAssetImportResultPtr, UE::Interchange::FSceneImportResultPtr>
		StartStep(FInterchangeImportTestData& Data) override;
	virtual FTestStepResults FinishStep(FInterchangeImportTestData& Data, FAutomationTestBase* CurrentTest) override;
	virtual FString GetContextString() const override;
	virtual bool HasScreenshotTest() const override;
	virtual FInterchangeTestScreenshotParameters GetScreenshotParameters() const override;
	virtual TSet<UClass*> GetFocusActorsAllowedClasses() const override;

	virtual bool CanEditPipelineSettings() const override;
	virtual void EditPipelineSettings() override;
	virtual void ClearPipelineSettings() override;

};
