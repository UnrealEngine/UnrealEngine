// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/InputDeviceMappingPolicy.h"
#include "HAL/PlatformProperties.h"
#include "Logging/LogSuppressionInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestHarness.h"
#include "TestRunner.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ApplicationCoreInputTests)

namespace UE::ApplicationCoreInput::Tests
{
	static void GlobalSetup()
	{
		// Hide the Display-level startup message of the async loader, which the tests do not use.
		// Its warnings and errors still show. The harness parsed the command line for log suppression
		// before calling this delegate, so re-process it before InitAll registers the category.
		FCommandLine::Append(TEXT(" -LogCmds=\"LogStreaming Warning\""));
		FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();

		InitAll(/*bAllowLogging*/ false, /*bMultithreaded*/ false);

		// The device mapper's config lookups (max platform user count, device mapping policy) are
		// statically cached on first use and ensure when the key is missing. The LLT boot config is
		// empty, so seed both keys before any test touches the mapper.
		const FString InputSettingsSection = FString::Printf(TEXT("InputPlatformSettings_%s InputPlatformSettings"), ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()));
		GConfig->SetInt(*InputSettingsSection, TEXT("MaxPlatformUserCount"), 64, GInputIni);
		GConfig->SetInt(*InputSettingsSection, TEXT("input.DeviceMappingPolicy"), static_cast<int32>(EInputDeviceMappingPolicy::PrimaryUserSharesKeyboardAndFirstGamepad), GInputIni);
	}

	static void GlobalTeardown()
	{
		CleanupAll();
	}

	struct FApplicationCoreInputTestsGlobalSetup
	{
		FApplicationCoreInputTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&GlobalSetup);
			FTestDelegates::GetGlobalTeardown().BindStatic(&GlobalTeardown);
		}
	};
	static FApplicationCoreInputTestsGlobalSetup GApplicationCoreInputTestsGlobalSetup;
}

TEST_CASE("ApplicationCoreInput::AutomationTests", "[ApplicationCoreInput]")
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();

	// The framework defaults to enumerating smoke tests only, and the ApplicationCore input tests are
	// EngineFilter, so widen the filter before gathering test names.
	Framework.SetRequestedTestFilter(EAutomationTestFlags_FilterMask);

	TArray<FAutomationTestInfo> Tests;
	Framework.GetValidTestNames(Tests);

	int32 NumTestsRun = 0;
	TArray<FString> Failures;
	for (const FAutomationTestInfo& Test : Tests)
	{
		const FString TestPath = Test.GetFullTestPath();
		if (!TestPath.StartsWith(TEXT("System.Runtime.ApplicationCore.")))
		{
			continue;
		}

		// Stream results to stdout as we go: a crashing test would otherwise hide the results of
		// every test that ran before it.
		printf("Running %s\n", TCHAR_TO_UTF8(*TestPath));
		fflush(stdout);

		Framework.StartTestByName(Test.GetTestName(), 0);
		FAutomationTestExecutionInfo ExecutionInfo;
		const bool bPassed = Framework.StopTest(ExecutionInfo);
		++NumTestsRun;

		if (!bPassed)
		{
			Failures.Add(TestPath);
			for (const FAutomationExecutionEntry& Entry : ExecutionInfo.GetEntries())
			{
				if (Entry.Event.Type == EAutomationEventType::Error)
				{
					Failures.Add(FString::Printf(TEXT("    %s"), *Entry.Event.Message));
					printf("  FAILED: %s\n", TCHAR_TO_UTF8(*Entry.Event.Message));
				}
			}
			fflush(stdout);
		}
	}

	for (const FString& Failure : Failures)
	{
		UNSCOPED_INFO(TCHAR_TO_UTF8(*Failure));
	}
	CHECK(Failures.IsEmpty());

	// Guard against the suite silently shrinking, e.g. a whole test file failing to register in
	// this target. Set to the ProgramContext test count: AsyncInputConsumer 20,
	// GameThreadInputEventConsumer 1, InputDeviceMapper 9, InputDeviceRegistry 9. Raise it when
	// adding tests.
	constexpr int32 MinExpectedTestCount = 39;
	CHECK(NumTestsRun >= MinExpectedTestCount);
}
