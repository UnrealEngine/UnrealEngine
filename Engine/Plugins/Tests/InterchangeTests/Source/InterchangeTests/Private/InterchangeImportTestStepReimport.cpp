// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeImportTestStepReimport.h"
#include "InterchangeImportTestData.h"
#include "Misc/PackageName.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeImportTestStepReimport)

TTuple<UE::Interchange::FAssetImportResultPtr, UE::Interchange::FSceneImportResultPtr> UInterchangeImportTestStepReimport::StartStep(FInterchangeImportTestData& Data)
{
	// Find the object we wish to reimport
	TArray<UObject*> PotentialObjectsToReimport;
	PotentialObjectsToReimport.Reserve(Data.ResultObjects.Num());

	for (UObject* ResultObject : Data.ResultObjects)
	{
		if (ResultObject->GetClass() == AssetTypeToReimport.Get())
		{
			PotentialObjectsToReimport.Add(ResultObject);
		}
	}

	UObject* AssetToReimport = nullptr;

	if (PotentialObjectsToReimport.Num() == 1)
	{
		AssetToReimport = PotentialObjectsToReimport[0];
	}
	else if (PotentialObjectsToReimport.Num() > 1 && !AssetNameToReimport.IsEmpty())
	{
		for (UObject* Object : PotentialObjectsToReimport)
		{
			if (Object->GetName() == AssetNameToReimport)
			{
				AssetToReimport = Object;
				break;
			}
		}
	}

	if (AssetToReimport == nullptr)
	{
		return {nullptr, nullptr};
	}

	// Start the Interchange import
	UE::Interchange::FScopedSourceData ScopedSourceData(SourceFileToReimport.FilePath);

	FImportAssetParameters Params;
	if (bUseOverridePipelineStack)
	{
		Params.OverridePipelines.Reserve(PipelineStack.Num());
		for (TObjectPtr<UInterchangePipelineBase> Pipeline : PipelineStack)
		{
			Params.OverridePipelines.Add(Pipeline);
		}
	}
	Params.bIsAutomated = true;
	Params.ReimportAsset = AssetToReimport;

	UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
	UE::Interchange::FAssetImportResultPtr AssetImportResult = InterchangeManager.ImportAssetAsync(Data.DestAssetPackagePath, ScopedSourceData.GetSourceData(), Params);
	return {AssetImportResult, nullptr};
}


FTestStepResults UInterchangeImportTestStepReimport::FinishStep(FInterchangeImportTestData& Data, FAutomationTestBase* CurrentTest)
{
	FTestStepResults Results;

	// If we need to perform a save and fresh reload of everything we imported, do it here
	if (bSaveThenReloadImportedAssets)
	{
		SaveReloadAssets(Data);
	}

	// Run all the tests
	bool bSuccess = PerformTests(Data, CurrentTest);

	Results.bTestStepSuccess = bSuccess;
	return Results;
}


FString UInterchangeImportTestStepReimport::GetContextString() const
{
	return FString(TEXT("Reimporting ")) + FPaths::GetCleanFilename(SourceFileToReimport.FilePath);
}

bool UInterchangeImportTestStepReimport::HasScreenshotTest() const
{
	return false;
}

FInterchangeTestScreenshotParameters UInterchangeImportTestStepReimport::GetScreenshotParameters() const
{
	return FInterchangeTestScreenshotParameters();
}

TSet<UClass*> UInterchangeImportTestStepReimport::GetFocusActorsAllowedClasses() const
{
	return TSet<UClass*>();
}

bool  UInterchangeImportTestStepReimport::CanEditPipelineSettings() const
{
	return false;
}

void  UInterchangeImportTestStepReimport::EditPipelineSettings()
{
}

void  UInterchangeImportTestStepReimport::ClearPipelineSettings()
{
}