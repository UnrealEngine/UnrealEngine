// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS


#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"

#include "Insights/Tests/InsightsTestUtils.h"

namespace UE::Insights::Tests::LatentCommands
{
	struct {
		const double Timeout = 10.0;
		const int64 ExpectedTraceSize = 3  * 1024 * 1024; // 3MB
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	} Constants;


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FExecuteTraceCommand, const FString, ExpectedCommand);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FResetSessionCommand, FInsightsTestUtils, Utils);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FVerifyEnabledChannelsCommand, const TArray<FString>, ExpectedChannelsList, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FCompareTraceAndSnapshotFileSizeCommand, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FVerifyTraceSnapshotSizeCommand, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FStopSessionCommand, FInsightsTestUtils, Utils, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FVerifyTraceSizeCommand, const FString, StoreDirPath, FAutomationTestBase*, Test);

	
	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FWaitForConnectionStatusCommand, const bool, bExpectedConnectionResult, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FKillUTSCommand, FAutomationTestBase*, Test, FInsightsTestUtils, Utils);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FDeleteCustomTraceFileCommand, const FString, TraceDirPath, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FDeleteDefaultTraceFileCommand, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FWaitTraceSnapshotNameAppearInLogCommand, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(TRACEINSIGHTS_API, FVerifyExpectedTraceSnapshotSizeCommand, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FWaitExpectedTraceFilesizeCommand, FInsightsTestUtils, Utils, FAutomationTestBase*, Test);


	DEFINE_EXPORTED_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(TRACEINSIGHTS_API, FVerifyFileCreated, const FString, FileNameToCheck, FAutomationTestBase*, Test);
}

#endif // WITH_DEV_AUTOMATION_TESTS
