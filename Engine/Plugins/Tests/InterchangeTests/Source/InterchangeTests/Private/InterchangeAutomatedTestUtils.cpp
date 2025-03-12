// Copyright Epic Games, Inc. All Rights Reserved.
#include "InterchangeAutomatedTestUtils.h"
#include "Editor.h"
#include "Editor/Transactor.h"

#include "AutomationBlueprintFunctionLibrary.h"
#include "Misc/AutomationTest.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "InterchangeHelper.h"
#include "InterchangeImportTestData.h"
#include "InterchangeImportTestPlan.h"
#include "InterchangeImportTestStepBase.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "Subsystems/UnrealEditorSubsystem.h"

bool FInterchangeIntializeStepCommand::Update()
{
	TestStepData->StepIndex = StepIndex;
	TestStepData->TestPlanData.ImportedAssets.Empty();
	TestStepData->Results = TestStepData->TestPlanData.TestPlan->Steps[TestStepData->StepIndex]->StartStep(TestStepData->TestPlanData);
	if (UE::Interchange::FAssetImportResultPtr AssetImportResults = TestStepData->Results.Get<0>())
	{
		AssetImportResults->WaitUntilDone();
	}

	if (UE::Interchange::FSceneImportResultPtr SceneImportResults = TestStepData->Results.Get<1>())
	{
		SceneImportResults->WaitUntilDone();
	}

	return true;
}

bool FInterchangeInterStepCollectResultCommand::Update()
{
	if (FAutomationTestBase* CurrentTest = FAutomationTestFramework::Get().GetCurrentTest())
	{
		FString Context = TestStepData->TestPlanData.AssetData.AssetName.ToString() + TEXT(": ") + TestStepData->TestPlanData.TestPlan->Steps[TestStepData->StepIndex]->GetContextString();
		CurrentTest->PushContext(Context);

		// Fill out list of result objects in the data object.
		// These are the UObject* results corresponding to imported assets.
		if (UE::Interchange::FAssetImportResultPtr AssetImportResults = TestStepData->Results.Get<0>())
		{
			for (UObject* ImportedObject : AssetImportResults->GetImportedObjects())
			{
				TestStepData->TestPlanData.ResultObjects.AddUnique(ImportedObject);
			}

			// Also add the InterchangeResultsContainer to the data so that tests can be run on it
			// (e.g. to check whether something imported with a specific expected error)
			TestStepData->TestPlanData.InterchangeResults = AssetImportResults->GetResults();

			// Fill out list of imported assets as FAssetData
			for (UObject* Object : AssetImportResults->GetImportedObjects())
			{
				TestStepData->TestPlanData.ImportedAssets.Emplace(Object);
			}
		}

		if (UE::Interchange::FSceneImportResultPtr SceneImportResults = TestStepData->Results.Get<1>())
		{
			for (UObject* ImportedObject : SceneImportResults->GetImportedObjects())
			{
				TestStepData->TestPlanData.ResultObjects.AddUnique(ImportedObject);
			}

			if (TestStepData->TestPlanData.InterchangeResults)
			{
				TestStepData->TestPlanData.InterchangeResults->Append(SceneImportResults->GetResults());
			}
			else
			{
				TestStepData->TestPlanData.InterchangeResults = SceneImportResults->GetResults();
			}
		}

		// We don't need the Interchange results object any more, as we've already taken everything from it that we need.
		// If we don't reset it, it will hold on to the trashed versions of the imported assets during GC.
		TestStepData->Results = {};
		//Make sure interchange result are not garbage collected in case we reload some packages
		if (TestStepData->TestPlanData.InterchangeResults)
		{
			TestStepData->TestPlanData.InterchangeResults->SetFlags(RF_Standalone);
		}
	}
	return true;
}

bool FInterchangeSetupScreenshotViewportCommand::Update()
{
	TArray<AActor*> ActorsInLevel;
	const bool bUseActorFilter = !ActorClassFilter.IsEmpty();
	for (UObject* Object : TestStepData->TestPlanData.ResultObjects)
	{
		if (bUseActorFilter)
		{
			if (ActorClassFilter.Contains(Object->GetClass()))
			{
				ActorsInLevel.Add(Cast<AActor>(Object));
			}
		}
		else if (Object->IsA<AActor>())
		{
			ActorsInLevel.Add(Cast<AActor>(Object));
		}
	}

	if (!ActorsInLevel.IsEmpty())
	{
		// Cache current view mode and wireframe opacity to be restored later during cleanup.
		TestStepData->CachedScreenshotParameters.WireframeOpacity = UAutomationBlueprintFunctionLibrary::GetEditorActiveViewportWireframeOpacity();
		TestStepData->CachedScreenshotParameters.ViewMode = UAutomationBlueprintFunctionLibrary::GetEditorActiveViewportViewMode();

		UAutomationBlueprintFunctionLibrary::SetEditorActiveViewportViewMode(ScreenshotParameters.ViewMode);
		UAutomationBlueprintFunctionLibrary::SetEditorActiveViewportWireframeOpacity(ScreenshotParameters.WireframeOpacity);

		// Reset Viewport Camera Position to Origin for consistent results.
		if (UUnrealEditorSubsystem* UnrealEditorSubsystem = GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>())
		{
			UnrealEditorSubsystem->SetLevelViewportCameraInfo(FVector::ZeroVector, FRotator::ZeroRotator);
		}

		constexpr bool bActiveViewportOnly = true;
		GEditor->MoveViewportCamerasToActor(ActorsInLevel, bActiveViewportOnly);
	}
	else
	{
		if (FAutomationTestBase* CurrentTest = FAutomationTestFramework::Get().GetCurrentTest())
		{
			if (bUseActorFilter)
			{
				const TArray<UClass*> ActorClasses = ActorClassFilter.Array();
				FString ClassNamesString = TEXT("");
				for (int32 ActorClassIndex = 0; ActorClassIndex < ActorClasses.Num(); ++ActorClassIndex)
				{
					ClassNamesString += ActorClasses[ActorClassIndex]->GetName();
					if (ActorClassIndex < ActorClasses.Num() - 1)
					{
						ClassNamesString += TEXT(", ");
					}
				}
				CurrentTest->AddWarning(FString::Printf(TEXT("Current scene does not contain any actors of classes: [%s]"), *ClassNamesString));
			}
			else
			{
				CurrentTest->AddWarning(TEXT("Current scene does not contain any actors"));
			}
		}
	}
	return true;
}

bool FInterchangeCaptureScreenshotCommand::Update()
{
	if (TestStepData->ScreenshotTask == nullptr)
	{
		const FString ScreenshotNameString = FString::Printf(TEXT("%s_%d"), *TestStepData->TestPlanData.AssetData.AssetName.ToString(), TestStepData->StepIndex);
		TestStepData->ScreenshotTask = UAutomationBlueprintFunctionLibrary::TakeHighResScreenshot(1280, 720, ScreenshotNameString, nullptr, false, false, ScreenshotParameters.ComparisonTolerance);
	}
	
	if (TestStepData->ScreenshotTask && !TestStepData->ScreenshotTask->IsValidTask())
	{
		if (FAutomationTestBase* CurrentTest = FAutomationTestFramework::Get().GetCurrentTest())
		{
			CurrentTest->AddError(TEXT("Screenshot Capture Task is not valid."));
			TestStepData->bSuccess = false;
		}
		return true;
	}

	return TestStepData->ScreenshotTask && TestStepData->ScreenshotTask->IsTaskDone();
}

bool FInterchangeInterStepPerformTestsAndCollectGarbageCommand::Update()
{
	FAutomationTestBase* CurrentTest = FAutomationTestFramework::Get().GetCurrentTest();

	// Restore Viewport Parameters
	UAutomationBlueprintFunctionLibrary::SetEditorActiveViewportViewMode(TestStepData->CachedScreenshotParameters.ViewMode);
	UAutomationBlueprintFunctionLibrary::SetEditorActiveViewportWireframeOpacity(TestStepData->CachedScreenshotParameters.WireframeOpacity);

	// Reset the Screenshot task so that next step could start a new task for screenshot.
	TestStepData->ScreenshotTask = nullptr;

	TestStepData->TestPlanData.TestPlan->Steps[TestStepData->StepIndex]->FinishStep(TestStepData->TestPlanData, CurrentTest);
	if (TestStepData->TestPlanData.InterchangeResults)
	{
		// Populate the automation test execution info with the interchange import results
		for (UInterchangeResult* Result : TestStepData->TestPlanData.InterchangeResults->GetResults())
		{
			switch (Result->GetResultType())
			{
			case EInterchangeResultType::Error:
			{
				if (CurrentTest)
				{
					CurrentTest->AddError(Result->GetText().ToString());
				}
				TestStepData->bSuccess = false;
				break;
			}
			case EInterchangeResultType::Warning:
			{
				if (CurrentTest)
				{
					CurrentTest->AddWarning(Result->GetText().ToString());
				}
				break;
			}
			}
		}
		TestStepData->TestPlanData.InterchangeResults->ClearFlags(RF_Standalone);
	}

	// Finished with the interchange results - null it so it will be GC'd later
	TestStepData->TestPlanData.InterchangeResults = nullptr;

	if (CurrentTest)
	{
		CurrentTest->PopContext();
	}

	// Collect garbage between every step, so that we remove renamed packages which come from the save+reload operation
	// Note we also reset the transaction buffer here to stop it from holding onto references which would prevent garbage collection.
	// @todo: not really a big fan of this; is there a better way of just disabling transactions?
	if ((GEditor != nullptr) && (GEditor->Trans != nullptr))
	{
		GEditor->Trans->Reset(FText::FromString("Discard undo history during Automation testing."));
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	return true;
}

// Called after all the steps.
bool FInterchangeTestCleanUpCommand::Update()
{
	TArray<UObject*> ObjectsToDelete;
	ObjectsToDelete.Reserve(ObjectsToDelete.Max() + TestStepData->TestPlanData.ResultObjects.Num());
	for (UObject* ResultObject : TestStepData->TestPlanData.ResultObjects)
	{
		if (AActor* Actor = Cast<AActor>(ResultObject))
		{
			constexpr bool bShouldModifyLevel = true;
			Actor->GetWorld()->EditorDestroyActor(Actor, bShouldModifyLevel);
			// Call UObject::Rename directly on actor to avoid AActor::Rename which unnecessarily unregister and re-register components
			Actor->UObject::Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
		}
		else
		{
			if (ResultObject && !ResultObject->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
			{
				ObjectsToDelete.Add(ResultObject);
			}
		}
	}
	//Make sure all compilation is done before deleting some objects
	FAssetCompilingManager::Get().FinishAllCompilation();

	constexpr bool bShowConfirmation = false;
	ObjectTools::ForceDeleteObjects(ObjectsToDelete, bShowConfirmation);
	return true;

}


bool FInterchangeTestAutomationTestSuccessCommand::Update()
{
	if (FAutomationTestBase* CurrentTest = FAutomationTestFramework::Get().GetCurrentTest())
	{
		CurrentTest->TestTrue(TEXT("Interchange Import Automation Test Success"), TestStepData->bSuccess);
	}
	return true;
}