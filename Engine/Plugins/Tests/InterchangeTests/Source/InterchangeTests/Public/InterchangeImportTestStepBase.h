// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangeManager.h"
#include "AutomationScreenshotOptions.h"
#include "Containers/EnumAsByte.h"
#include "Engine/EngineBaseTypes.h"
#include "InterchangeImportTestStepBase.generated.h"

class ACameraActor;
class FAutomationTestExecutionInfo;
struct FInterchangeImportTestData;
struct FInterchangeTestFunction;


struct FTestStepResults
{
	bool bTestStepSuccess = true;
	bool bTriggerGC = false;
};

USTRUCT(BlueprintType)
struct FInterchangeTestScreenshotParameters
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = General)
	FString FocusActorName;

	UPROPERTY(EditAnywhere, Category = General)
	TSubclassOf<AActor> FocusActorClass;

	UPROPERTY(EditAnywhere, Category = General)
	EComparisonTolerance ComparisonTolerance = EComparisonTolerance::Low;

	UPROPERTY(EditAnywhere, Category = General)
	TEnumAsByte<EViewModeIndex> ViewMode = EViewModeIndex::VMI_Lit;

	UPROPERTY(EditAnywhere, Category = General)
	float WireframeOpacity = 0.2f;
};


UCLASS(BlueprintType, EditInlineNew, Abstract, autoExpandCategories = (General, Test))
class INTERCHANGETESTS_API UInterchangeImportTestStepBase : public UObject
{
	GENERATED_BODY()

public:
	/** An array of results to check against */
	UPROPERTY(EditAnywhere, Category = General)
	TArray<FInterchangeTestFunction> Tests;

public:
	virtual TTuple<UE::Interchange::FAssetImportResultPtr, UE::Interchange::FSceneImportResultPtr>
		StartStep(FInterchangeImportTestData& Data) PURE_VIRTUAL(UInterchangeImportTestStepBase::StartStep, return {}; );
	virtual FTestStepResults FinishStep(FInterchangeImportTestData& Data, FAutomationTestBase* CurrentTest) PURE_VIRTUAL(UInterchangeImportTestStepBase::FinishStep, return {}; );
	virtual FString GetContextString() const PURE_VIRTUAL(UInterchangeImportTestStepBase::GetContextString, return {}; );
	virtual bool HasScreenshotTest() const PURE_VIRTUAL(UInterchangeImportTestStepBase::HasScreenshotTest, return false; );
	virtual FInterchangeTestScreenshotParameters GetScreenshotParameters() const PURE_VIRTUAL(UInterchangeImportTestStepBase::GetScreenshotParameters, return FInterchangeTestScreenshotParameters{}; );
	
	virtual bool CanEditPipelineSettings() const PURE_VIRTUAL(UInterchangeImportTestStepBase::CanEditPipelineSettings, return false; );
	virtual void EditPipelineSettings() PURE_VIRTUAL(UInterchangeImportTestStepBase::EditPipelineSettings);
	virtual void ClearPipelineSettings() PURE_VIRTUAL(UInterchangeImportTestStepBase::ClearPipelineSettings);

	bool PerformTests(FInterchangeImportTestData& Data, FAutomationTestBase* CurrentTest);
protected:
	void SaveReloadAssets(FInterchangeImportTestData& Data);
};
