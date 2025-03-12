// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangeImportTestStepBase.h"
#include "UObject/StrongObjectPtr.h"
#include "InterchangeTestPlanPipelineSettings.h"

#include "InterchangeImportTestStepImport.generated.h"

class UInterchangePipelineBase;
class UWorld;

UCLASS(BlueprintType, AutoExpandCategories = ("General", "Screenshot Comparison"), Meta = (DisplayName = "Import a file"))
class INTERCHANGETESTS_API UInterchangeImportTestStepImport : public UInterchangeImportTestStepBase
{
	GENERATED_BODY()

public:
	UInterchangeImportTestStepImport(const FObjectInitializer& InObjectInitializer);

	/** The source file to import (path relative to the json script) */
	UPROPERTY(EditAnywhere, Category = General)
	FFilePath SourceFile;

	/** Whether the import should use the override pipeline stack */
	UPROPERTY(EditAnywhere, Category = General)
	bool bUseOverridePipelineStack = false;

	/** The pipeline stack to use when importing (an empty array will use the defaults) */
	UPROPERTY(EditAnywhere, Instanced, Category = General, meta=(DisplayName="Override Pipeline Stack", EditCondition = "bUseOverridePipelineStack", MaxPropertyDepth = 1))
	TArray<TObjectPtr<UInterchangePipelineBase>> PipelineStack;

	UPROPERTY(EditAnywhere, Category = General)
	FInterchangeTestPlanPipelineSettings PipelineSettings;

	/** Whether the destination folder should be emptied prior to import */
	UPROPERTY(EditAnywhere, Category = General)
	bool bEmptyDestinationFolderPriorToImport = true;

	/** Whether imported assets should be saved and freshly reloaded after import */
	UPROPERTY(EditAnywhere, Category = General, meta=(EditCondition="!bImportIntoLevel"))
	bool bSaveThenReloadImportedAssets = true;

	/**  Whether we should use the import into level workflow */
	UPROPERTY(EditAnywhere, Category = General)
	bool bImportIntoLevel = false;

	/**  Screen Shot Comparison when Importing in Level */
	UPROPERTY(EditAnywhere, Category = "Screenshot Comparison", meta = (AllowedClasses = "/Script/Engine.World", EditCondition = "bImportIntoLevel"))
	FSoftObjectPath WorldPath;

	UPROPERTY(EditAnywhere, Category = "Screenshot Comparison", meta = (EditCondition = "bImportIntoLevel"))
	TArray<TSubclassOf<AActor>> FocusActorClasses;

	UPROPERTY(EditAnywhere, Category = "Screenshot Comparison", meta = (EditCondition = "bImportIntoLevel"))
	FInterchangeTestScreenshotParameters ScreenshotParameters;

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

	bool ShouldImportIntoLevelChangeRequireMessageBox() const;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	TStrongObjectPtr<UWorld> TransientWorld;
};
