// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/AutomationTest.h"
#include "InterchangeImportTestStepBase.h"
#include "InterchangeManager.h"
#include "InterchangeImportTestData.h"

class UAutomationEditorTask;
class UClass;

struct FInterchangeAutomationTestStepData
{
	FInterchangeImportTestData TestPlanData;
	FInterchangeTestScreenshotParameters CachedScreenshotParameters;
	TTuple<UE::Interchange::FAssetImportResultPtr, UE::Interchange::FSceneImportResultPtr> Results;
	UAutomationEditorTask* ScreenshotTask = nullptr;
	int32 StepIndex = 0;
	bool bSuccess = true;
};

using InterchangeAutomationTestStepDataRef = TSharedRef< FInterchangeAutomationTestStepData, ESPMode::ThreadSafe>;

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FInterchangeIntializeStepCommand, InterchangeAutomationTestStepDataRef, TestStepData, int32, StepIndex);

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FInterchangeInterStepCollectResultCommand, InterchangeAutomationTestStepDataRef, TestStepData);

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FInterchangeInterStepPerformTestsAndCollectGarbageCommand, InterchangeAutomationTestStepDataRef, TestStepData);

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FInterchangeTestCleanUpCommand, InterchangeAutomationTestStepDataRef, TestStepData);

DEFINE_LATENT_AUTOMATION_COMMAND_THREE_PARAMETER(FInterchangeSetupScreenshotViewportCommand, InterchangeAutomationTestStepDataRef, TestStepData, TSet<UClass*>, ActorClassFilter, FInterchangeTestScreenshotParameters, ScreenshotParameters);

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FInterchangeCaptureScreenshotCommand, InterchangeAutomationTestStepDataRef, TestStepData, FInterchangeTestScreenshotParameters, ScreenshotParameters);

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FInterchangeTestAutomationTestSuccessCommand, InterchangeAutomationTestStepDataRef, TestStepData);
