// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetCompilingManager.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "InterchangeHelper.h"
#include "InterchangeImportTestData.h"
#include "InterchangeImportTestPlan.h"
#include "InterchangeImportTestStepBase.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FInterchangeImportTest, FAutomationTestBase, UE::Interchange::FInterchangeImportTestPlanStaticHelpers::GetBeautifiedTestName(), EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInterchangeImportTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	// For now, we can't run Interchange automation tests on Mac, as there's a problem with the InterchangeWorker. For now, do nothing on Mac.
	// @todo: find a solution to this
#if PLATFORM_MAC || PLATFORM_LINUX
	return;
#endif

	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	TArray<FAssetData> AllTestPlans;
	AssetRegistryModule.Get().GetAssetsByClass(UInterchangeImportTestPlan::StaticClass()->GetClassPathName(), AllTestPlans, true);

	// Get a list of all paths containing InterchangeTestPlan assets
	TSet<FString> Paths;
	for (const FAssetData& TestPlan : AllTestPlans)
	{
		Paths.Add(TestPlan.GetObjectPathString());
	}

	// And create a sorted list from the set.
	// Each unique path will be a sub-entry in the automated test list.
	// All test plans within a given folder will be executed in parallel.

	Paths.Sort([](const FString& A, const FString& B) { return A < B; });

	for (const FString& Path : Paths)
	{
		using namespace UE::Interchange;
		OutTestCommands.Add(Path);
		OutBeautifiedNames.Add(FInterchangeImportTestPlanStaticHelpers::GetTestNameFromObjectPathString(Path));
	}
}


bool FInterchangeImportTest::RunTest(const FString& Path)
{
	// For now, we can't run Interchange automation tests on Mac, as there's a problem with the InterchangeWorker. For now, do nothing on Mac.
	// @todo: find a solution to this
#if PLATFORM_MAC || PLATFORM_LINUX
	return true;
#endif

	static const auto CVarInterchangeFbx = IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.Import.FBX"));
	bool IsInterchangeFbxEnabled = CVarInterchangeFbx->GetBool();
	UE::Interchange::FScopedLambda IsInterchangeEnabledGuard([&IsInterchangeFbxEnabled]()
		{
			CVarInterchangeFbx->Set(IsInterchangeFbxEnabled, ECVF_SetByConsole);
		});
	//Make sure interchange is enabled for fbx
	CVarInterchangeFbx->Set(true, ECVF_SetByConsole);

	
	FInterchangeImportTestData TestPlanData;
	FName PackageName = FName(FPaths::GetBaseFilename(Path, false));
	FName PackagePath = FName(FPaths::GetPath(Path));
	FName AssetName = FName(FPaths::GetBaseFilename(Path, true));
	FTopLevelAssetPath ClassName = UInterchangeImportTestPlan::StaticClass()->GetClassPathName();
	TestPlanData.AssetData = FAssetData(PackageName, PackagePath, AssetName, ClassName);
	TestPlanData.TestPlan = CastChecked<UInterchangeImportTestPlan>(TestPlanData.AssetData.GetAsset());
	
	if (!ensure(TestPlanData.TestPlan))
	{
		return false;
	}

	// Base path to import assets to

	FString SubDirToUse = TEXT("Interchange/ImportTest/");
	FString BasePackagePath = FString(TEXT("/Temp/")) / SubDirToUse;
	FString BaseFilePath = FPaths::ProjectSavedDir() / SubDirToUse;

	// Clear out the folder contents before we do anything else

	const bool bRequireExists = false;
	const bool bDeleteRecursively = true;
	IFileManager::Get().DeleteDirectory(*BaseFilePath, bRequireExists, bDeleteRecursively);

	TTuple<UE::Interchange::FAssetImportResultPtr, UE::Interchange::FSceneImportResultPtr> Results;

	int32 StepIndex = 0;
	bool bFoundValidSteps = true;
	bool bSuccess = true;

	while (bFoundValidSteps)
	{
		bFoundValidSteps = false;
		TestPlanData.ImportedAssets.Empty();

		FString TestPlanAssetName = TestPlanData.AssetData.AssetName.ToString().Replace(TEXT("/"), TEXT("_"));
		TestPlanData.DestAssetPackagePath = BasePackagePath / TestPlanAssetName;
		TestPlanData.DestAssetFilePath = BaseFilePath / TestPlanAssetName;

		const bool bAddRecursively = true;
		IFileManager::Get().MakeDirectory(*TestPlanData.DestAssetFilePath, bAddRecursively);

		if (TestPlanData.TestPlan)
		{
			if (TestPlanData.TestPlan->Steps.IsValidIndex(StepIndex))
			{
				bFoundValidSteps = true;
				Results = TestPlanData.TestPlan->Steps[StepIndex]->StartStep(TestPlanData);
			}
		}
		

		if (bFoundValidSteps)
		{
			UE::Interchange::FAssetImportResultPtr AssetImportResults = Results.Get<0>();
			UE::Interchange::FSceneImportResultPtr SceneImportResults = Results.Get<1>();

			if (AssetImportResults)
			{
				AssetImportResults->WaitUntilDone();
			}

			if (SceneImportResults)
			{
				SceneImportResults->WaitUntilDone();
			}


			// Start post-steps
			if (TestPlanData.TestPlan)
			{
				if (TestPlanData.TestPlan->Steps.IsValidIndex(StepIndex))
				{
					FString Context = TestPlanData.AssetData.AssetName.ToString() + TEXT(": ") + TestPlanData.TestPlan->Steps[StepIndex]->GetContextString();
					ExecutionInfo.PushContext(Context);

					// Fill out list of result objects in the data object.
					// These are the UObject* results corresponding to imported assets.
					if (AssetImportResults)
					{
						for (UObject* ImportedObject : AssetImportResults->GetImportedObjects())
						{
							TestPlanData.ResultObjects.AddUnique(ImportedObject);
						}

						// Also add the InterchangeResultsContainer to the data so that tests can be run on it
						// (e.g. to check whether something imported with a specific expected error)
						TestPlanData.InterchangeResults = AssetImportResults->GetResults();

						// Fill out list of imported assets as FAssetData
						for (UObject* Object : AssetImportResults->GetImportedObjects())
						{
							TestPlanData.ImportedAssets.Emplace(Object);
						}
					}

					if (SceneImportResults)
					{
						for (UObject* ImportedObject : SceneImportResults->GetImportedObjects())
						{
							TestPlanData.ResultObjects.AddUnique(ImportedObject);
						}

						if (TestPlanData.InterchangeResults)
						{
							TestPlanData.InterchangeResults->Append(SceneImportResults->GetResults());
						}
						else
						{
							TestPlanData.InterchangeResults = SceneImportResults->GetResults();
						}
					}

					// We don't need the Interchange results object any more, as we've already taken everything from it that we need.
					// If we don't reset it, it will hold on to the trashed versions of the imported assets during GC.
					Results = {};
					//Make sure interchange result are not garbage collected in case we reload some packages
					if (TestPlanData.InterchangeResults)
					{
						TestPlanData.InterchangeResults->SetFlags(RF_Standalone);
					}
					TestPlanData.TestPlan->Steps[StepIndex]->FinishStep(TestPlanData, ExecutionInfo);

					if (TestPlanData.InterchangeResults)
					{
						// Populate the automation test execution info with the interchange import results
						for (UInterchangeResult* Result : TestPlanData.InterchangeResults->GetResults())
						{
							switch (Result->GetResultType())
							{
							case EInterchangeResultType::Error:
								ExecutionInfo.AddError(Result->GetText().ToString());
								bSuccess = false;
								break;

							case EInterchangeResultType::Warning:
								ExecutionInfo.AddWarning(Result->GetText().ToString());
								break;
							}
						}
						TestPlanData.InterchangeResults->ClearFlags(RF_Standalone);
					}

					// Finished with the interchange results - null it so it will be GC'd later
					TestPlanData.InterchangeResults = nullptr;

					ExecutionInfo.PopContext();
				}
			}

			// Collect garbage between every step, so that we remove renamed packages which come from the save+reload operation
			// Note we also reset the transaction buffer here to stop it from holding onto references which would prevent garbage collection.
			// @todo: not really a big fan of this; is there a better way of just disabling transactions?
			if ((GEditor != nullptr) && (GEditor->Trans != nullptr))
			{
				GEditor->Trans->Reset(FText::FromString("Discard undo history during FBX Automation testing."));
			}
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}

		StepIndex++;
	}

	TArray<UObject*> ObjectsToDelete;
	ObjectsToDelete.Reserve(ObjectsToDelete.Max() + TestPlanData.ResultObjects.Num());
	for (UObject* ResultObject : TestPlanData.ResultObjects)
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

	return bSuccess;
}
