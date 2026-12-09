// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFScreenshotComparison.h"

#include "AutomationWorkerMessages.h"
#include "HAL/FileManager.h"
#include "ImageComparer.h"
#include "Interfaces/IScreenShotManager.h"
#include "Interfaces/IScreenShotToolsModule.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestScreenshotCompare)

namespace UE::MTF::Screenshot
{
	FMTFScreenshotComparison CompareAgainstApproved(const FString& ApprovedPath, const FString& IncomingPath, bool bPublishReport)
	{
		FMTFScreenshotComparison Comparison;

		if (!IFileManager::Get().FileExists(*ApprovedPath))
		{
			Comparison.ErrorText = FString::Printf(TEXT("No approved image at %ls"), *ApprovedPath);
			return Comparison;
		}

		if (!IFileManager::Get().FileExists(*IncomingPath))
		{
			Comparison.ErrorText = FString::Printf(TEXT("No captured image at %ls"), *IncomingPath);
			return Comparison;
		}

		IScreenShotToolsModule* ScreenShotModule = FModuleManager::Get().LoadModulePtr<IScreenShotToolsModule>("ScreenShotComparisonTools");

		if (ScreenShotModule == nullptr)
		{
			Comparison.ErrorText = TEXT("ScreenShotComparisonTools is unavailable in this target");
			return Comparison;
		}

		IScreenShotManagerPtr ScreenShotManager = ScreenShotModule->GetScreenShotManager();

		if (!ScreenShotManager.IsValid())
		{
			Comparison.ErrorText = TEXT("ScreenShotComparisonTools returned no manager");
			return Comparison;
		}

		TMap<FString, FString> ApprovedToIncoming;
		ApprovedToIncoming.Add(ApprovedPath, IncomingPath);

		// The report folder is built from these, so leaving them empty makes every failure overwrite the last one's images.
		FAutomationScreenshotMetadata Metadata;
		Metadata.Context = TEXT("ModularTest");
		Metadata.ScreenShotName = FPaths::GetBaseFilename(IncomingPath);
		Metadata.TestName = Metadata.ScreenShotName;
		Metadata.Platform = FPlatformProperties::IniPlatformName();

		const TSharedPtr<FImageComparisonResult> FirstFailure = ScreenShotManager->CompareImageSequence(ApprovedToIncoming, Metadata);

		if (!FirstFailure.IsValid())
		{
			Comparison.bMatched = true;
			return Comparison;
		}

		// Publishes the approved/incoming/delta paths to the automation report; the verdict itself
		// travels in the return value, because GetCurrentTest() is null once MTF unregisters.
		if (bPublishReport)
		{
			ScreenShotManager->NotifyAutomationTestFrameworkOfImageComparison(*FirstFailure);
		}

		Comparison.bMatched = FirstFailure->AreSimilar();

		if (!Comparison.bMatched)
		{
			Comparison.ErrorText = FirstFailure->ErrorMessage.IsEmpty()
				? FString::Printf(TEXT("Captured image differs from %ls"), *ApprovedPath)
				: FirstFailure->ErrorMessage.ToString();
		}

		return Comparison;
	}
}
