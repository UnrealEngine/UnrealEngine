// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/GameEngine.h"
#include "EnhancedInputDeveloperSettings.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/WorldSettings.h"
#include "Logging/LogSuppressionInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigContext.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestHarness.h"
#include "TestRunner.h"
#include "UObject/Package.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, EnhancedInputTests)

namespace UE::EnhancedInput::Tests
{
	static void GlobalSetup()
	{
		// Build the platform registry while real file IO is still available - InitAll switches to the
		// platform file stub and the registry caches its (then empty) ini scan on first use. Enhanced
		// Input needs it populated to resolve UEnhancedInputPlatformSettings for the current platform.
		FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos();

		// DuplicateObject (used by Enhanced Input to instance triggers/modifiers) serializes with
		// unversioned properties, gated behind a config flag whose value is statically cached on
		// first query. Inject it via command line so even the initial stubbed, fileless config init
		// sees it.
		FCommandLine::Append(TEXT(" -ini:Engine:[Core.System]:CanUseUnversionedPropertySerialization=True"));

		// The UMG/Slate style set canary-checks for its texture/font assets (e.g. Checkerboard.png) and,
		// finding none under the platform file stub, deliberately builds an empty style set and falls
		// back to safe defaults - logging a benign cascade of "asset not detected" / missing-style
		// warnings as it does so (this same cascade appears in a normal cooked FortniteGame boot). There
		// is no missing content to genuinely "fix" here: the empty-style path is the engine's intended
		// behavior for a contentless boot, so drop just these two Slate categories to Error to keep the
		// expected noise out of the test output while genuine errors still surface (mirrors the -LogCmds
		// approach used by AutoRTFMTests and MassTests).
		//
		// Every other boot-time warning category is handled at the source rather than suppressed here:
		//   - Missing engine content (LogStreamingMissing / LogUObjectGlobals): the LLT harness registers
		//     the engine default assets as known-missing before engine modules load
		//     (CoreUObjectUtilities.cpp::LoadUObjectModule), and both the async loader (AsyncLoading2.cpp)
		//     and StaticLoadObject (UObjectGlobals.cpp) now consult that set, so the loads stay quiet.
		//   - Missing audio config (LogAudio): the harness seeds the [Audio] section into the (otherwise
		//     empty, stubbed) config before the audio device manager pre-initializes on IniSystemReady
		//     (Initialization.cpp::PreInitPreStartup), so it reads valid config instead of warning.
		// None of those need a log filter masking a genuine error.
		FCommandLine::Append(TEXT(" -LogCmds=\"LogSlate Error, LogSlateStyle Error\""));

		// The harness already parsed the command line for log suppression before invoking this
		// delegate (FTestRunner::GlobalSetup runs ProcessConfigAndCommandLine ahead of the global
		// setup callback), so the -LogCmds appended above would otherwise be ignored. Re-process it
		// here, still before InitAll: the overrides are recorded in BootAssociations and applied to
		// the warning-emitting categories (LogAudio, LogSlate, ...) as they register during module
		// loading inside InitAll.
		FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();

		InitAll(/*bAllowLogging*/ false, /*bMultithreaded*/ false);

		// Startup ran with the platform file stub so that CDO construction couldn't pull in real
		// content packages. The tests themselves need real (read-only) file access, e.g. for the
		// DataDrivenPlatformInfo scan behind UEnhancedInputPlatformSettings.
		UseDefaultPlatformFile();

		// GConfig was initialized while the stub was active and is therefore empty. The input stack
		// is heavily config driven - in particular Enhanced Input skips every mapping context whose
		// project-default input mode query is empty (empty queries never match) - so reload the
		// relevant branches from the real ini files.
		FConfigContext::ForceReloadIntoGConfig().Load(TEXT("Engine"));
		FConfigContext::ForceReloadIntoGConfig().Load(TEXT("Input"));
		FConfigContext::ForceReloadIntoGConfig().Load(TEXT("Game"));

		FModuleManager::Get().LoadModule(TEXT("EnhancedInput"));
		FModuleManager::Get().LoadModule(TEXT("EnhancedInputTestSuite"));

		// These CDOs were constructed against the empty config; refresh the cached values.
		GetMutableDefault<UInputSettings>()->ReloadConfig();
		GetMutableDefault<UPlayerInput>()->ReloadConfig();
		GetMutableDefault<UEnhancedPlayerInput>()->ReloadConfig();
		GetMutableDefault<UEnhancedInputDeveloperSettings>()->ReloadConfig();

		// The input tests create worlds, which needs GEngine for world settings spawning. A full
		// UEngine::Init is neither possible nor wanted here, so provide a minimally viable instance.
		if (GEngine == nullptr)
		{
			GEngine = NewObject<UGameEngine>(GetTransientPackage(), TEXT("EnhancedInputTestEngine"));
			GEngine->WorldSettingsClass = AWorldSettings::StaticClass();
			GEngine->AddToRoot();
		}
	}

	static void GlobalTeardown()
	{
		GEngine = nullptr;
		CleanupAll();
	}

	struct FEnhancedInputTestsGlobalSetup
	{
		FEnhancedInputTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&GlobalSetup);
			FTestDelegates::GetGlobalTeardown().BindStatic(&GlobalTeardown);
		}
	};
	static FEnhancedInputTestsGlobalSetup GEnhancedInputTestsGlobalSetup;
}

TEST_CASE("EnhancedInput::AutomationTests", "[EnhancedInput]")
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();

	// The framework defaults to enumerating smoke tests only, and the Enhanced Input tests are
	// EngineFilter, so widen the filter before gathering test names.
	Framework.SetRequestedTestFilter(EAutomationTestFlags_FilterMask);

	TArray<FAutomationTestInfo> Tests;
	Framework.GetValidTestNames(Tests);

	int32 NumTestsRun = 0;
	TArray<FString> Failures;
	for (const FAutomationTestInfo& Test : Tests)
	{
		const FString TestPath = Test.GetFullTestPath();
		if (!TestPath.StartsWith(TEXT("Input.")))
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

	// Guard against the suite silently shrinking, e.g. tests failing to register in this target.
	// The suite has ~70 tests at the time of writing.
	CHECK(NumTestsRun >= 50);
}
