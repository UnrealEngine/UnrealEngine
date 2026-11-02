// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "MLDeformerGeomCacheTrainingModel.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MLDeformer::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerTrainingArchiveFailureTest,
		"MLDeformer.Training.ArchiveCreationFailure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FMLDeformerTrainingArchiveFailureTest::RunTest(const FString& Parameters)
	{
		TStrongObjectPtr<UMLDeformerGeomCacheTrainingModel> TrainingModelOwner(NewObject<UMLDeformerGeomCacheTrainingModel>());
		UMLDeformerGeomCacheTrainingModel* TrainingModel = TrainingModelOwner.Get();
		if (!TrainingModel)
		{
			AddError(TEXT("Unable to create the training model fixture"));
			return false;
		}

		IFileManager& FileManager = IFileManager::Get();
		const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/MLDeformerArchiveFailure") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString BlockedPath = Directory / TEXT("blocked_directory");
		const FString InputsPath = Directory / TEXT("inputs.bin");
		const FString OutputsPath = Directory / TEXT("outputs.bin");
		if (!TestTrue(TEXT("Create archive fixture directory"), FileManager.MakeDirectory(*Directory, true)))
		{
			return false;
		}
		ON_SCOPE_EXIT
		{
			FileManager.Delete(*InputsPath);
			FileManager.Delete(*OutputsPath);
			FileManager.Delete(*BlockedPath);
			FileManager.DeleteDirectory(*Directory, false, false);
		};
		if (!TestTrue(TEXT("Create file blocking child paths"), FFileHelper::SaveStringToFile(TEXT("File blocks child paths"), *BlockedPath)))
		{
			return false;
		}

		AddExpectedError(TEXT("Failed to create inputs buffer file"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("Input archive creation failure returns safely"),
			TrainingModel->GenerateBasicInputsAndOutputBuffers(BlockedPath / TEXT("inputs.bin"), OutputsPath));
		TestTrue(TEXT("Output archive was created"), FileManager.FileExists(*OutputsPath));
		TestTrue(TEXT("Input creation failure releases the output archive"), FileManager.Delete(*OutputsPath, true));

		AddExpectedError(TEXT("Failed to create output buffer file"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("Output archive creation failure returns safely"),
			TrainingModel->GenerateBasicInputsAndOutputBuffers(InputsPath, BlockedPath / TEXT("outputs.bin")));
		TestTrue(TEXT("Input archive was created"), FileManager.FileExists(*InputsPath));
		TestTrue(TEXT("Output creation failure releases the input archive"), FileManager.Delete(*InputsPath, true));
		return !HasAnyErrors();
	}
}

#endif
