// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutomationTestRunner.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AutomationEvent.h"

#if WITH_AUTOMATION_WORKER

namespace AutoRTFM
{

FAutomationTestRunner::FAutomationTestRunner()
{
}

bool
FAutomationTestRunner::RunTests(const TCHAR* TestFilter)
{
	constexpr int32 ExpectedTestCount = 2048;

	TArray<FAutomationTestInfo> TestInfos;
	TestInfos.Empty(ExpectedTestCount);

	FAutomationTestFramework& TestFramework = FAutomationTestFramework::Get();
	TestFramework.SetRequestedTestFilter(EAutomationTestFlags::SmokeFilter | EAutomationTestFlags::EngineFilter);
	TestFramework.GetValidTestNames(TestInfos);
	int TestCount = TestInfos.Num();

	// Stack walking doesn't work properly on Windows when omitting frame pointers. See WindowsPlatformStackWalk.cpp.
	const bool bCaptureStack = TestFramework.GetCaptureStack();
	TestFramework.SetCaptureStack(false);

	bool AllPassed = true;
	int32 PassedCount = 0;
	int32 FailedCount = 0;

	const double TestStartTime = FPlatformTime::Seconds();

	for (int TestIt = 0; TestIt != TestCount; ++TestIt)
	{
		const FAutomationTestInfo& TestInfo = TestInfos[TestIt];
		const FString& TestFullPath = TestInfo.GetFullTestPath();

		if (!(TestInfo.GetTestFlags() & EAutomationTestFlags::SupportsAutoRTFM) && !TestFullPath.Contains("AutoRTFM"))
		{
			continue;
		}

		if (TestFilter && !TestFullPath.Contains(TestFilter))
		{
			continue;
		}

		constexpr int32 RoleIndex = 0;
		UE_LOGF(LogAutoRTFMEngineTests, Display, "Running %ls", *TestFullPath);
		TestFramework.StartTestByName(TestInfo.GetTestName(), RoleIndex);
        TestFramework.ExecuteLatentCommands();

		FAutomationTestExecutionInfo ExecutionInfo;
		if (!TestFramework.StopTest(ExecutionInfo))
		{
			for (const FAutomationExecutionEntry& Entry : ExecutionInfo.GetEntries())
			{
				switch(Entry.Event.Type)
				{
					case EAutomationEventType::Info:
						UE_LOGF(LogAutoRTFMEngineTests, Display, "%ls", *Entry.Event.Message);
						break;
					case EAutomationEventType::Warning:
						UE_LOGF(LogAutoRTFMEngineTests, Warning, "%ls", *Entry.Event.Message);
						break;
					case EAutomationEventType::Error:
						UE_LOGF(LogAutoRTFMEngineTests, Error, "%ls", *Entry.Event.Message);
						break;
				}
			}

			AllPassed = false;
			++FailedCount;
		}
		else
		{
			++PassedCount;
		}
	}

	const double TestEndTime = FPlatformTime::Seconds();

	const double TestTime = TestEndTime - TestStartTime;
	UE_LOGF(LogAutoRTFMEngineTests, Display, "Tests took %.3lf seconds to execute", TestTime);
	UE_LOGF(LogAutoRTFMEngineTests, Display, "Tests: %d passed, %d failed", PassedCount, FailedCount);
	if (PassedCount + FailedCount == 0)
	{
		UE_LOGF(LogAutoRTFMEngineTests, Error, "No tests matched the requested filter");
		AllPassed = false;
	}

	TestFramework.SetCaptureStack(bCaptureStack);

	return AllPassed;
}

}

#endif
