// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestCommandlet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularTestCommandlet)

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestRunner.h"
#include "ModularTestLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/App.h"
#include "Engine/Engine.h"
#include "HAL/PlatformProcess.h"
#include "Modules/ModuleManager.h"
#include "RenderFrameBoundary.h"
#include "RenderingThread.h"
#if WITH_AUTOMATION_WORKER
#include "IAutomationWorkerModule.h"
#endif

UModularTestCommandlet::UModularTestCommandlet()
{
	LogToConsole = true;
}

int32 UModularTestCommandlet::Main(const FString& Params)
{
#if !WITH_AUTOMATION_WORKER
	// Commandlet dispatch drives tests through the automation worker; without it the controller's
	// FindWorkers handshake can never complete, so fail rather than spin a loop that never exits.
	UE_LOGF(LogModularTest, Error, "[ModularTestCommandlet] AutomationWorker unavailable in this build configuration; commandlet mode cannot run tests.");
	return 1;
#else
	FModularTestRunParams RunParams;

	FString RunValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("ModularTest.Run="), RunValue))
	{
		RunParams.PluginNames = FModularTestRunner::ParseRunValuePluginNames(RunValue);

		if (RunParams.PluginNames.IsEmpty())
		{
			UE_LOGF(LogModularTest, Error, "[ModularTestCommandlet] '%ls' named no plugin to run. Use -ModularTest.RunAll to sweep everything.", *RunValue);
			return 1;
		}
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("ModularTest.RunAll")))
	{
		RunParams.bRunAll = true;
	}
	else
	{
		UE_LOGF(LogModularTest, Error, "[ModularTestCommandlet] Missing -ModularTest.Run=<Plugin> or -ModularTest.RunAll");
		return 1;
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("ModularTest.TestDependencies")))
	{
		RunParams.bTestDependencies = true;
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("ModularTest.ListTestOrder")))
	{
		RunParams.bListTestOrder = true;
	}
	FString FilterValue;
	FParse::Value(FCommandLine::Get(), TEXT("ModularTest.Filter="), FilterValue);

	RunParams.TestNameFilter = FilterValue;
	RunParams.TestFilter = FModularTestRunParams::CreateNameFilter(FilterValue, RunParams.bRunAll);
	// Under commandlet, an empty filtered set must trigger engine exit - otherwise the Tick loop
	// below spins forever waiting for a run that never dispatches.
	RunParams.bExitOnEmpty = true;
	UE_LOGF(LogModularTest, Display, "[ModularTestCommandlet] Starting test run (IsRunningCommandlet: true)");

	// A commandlet never runs FEngineLoop::Tick, the only thing that pumps the automation worker's
	// inbox, so load the worker up-front and tick it here or the controller's FindWorkers never completes.
	IAutomationWorkerModule& AutomationWorker = FModuleManager::LoadModuleChecked<IAutomationWorkerModule>("AutomationWorker");

	FModularTestRunner::RunTests(MoveTemp(RunParams));

	double LastTime = FPlatformTime::Seconds();
	while (!IsEngineExitRequested())
	{
		double CurrentTime = FPlatformTime::Seconds();
		FApp::SetDeltaTime(CurrentTime - LastTime);
		LastTime = CurrentTime;

		const bool bIdleMode = false;
		TickEngineAndSubmitRenderFrame(*GEngine, FApp::GetDeltaTime(), bIdleMode);

		// This loop never ends a render thread frame, which is where the resource pools age.
		ENQUEUE_RENDER_COMMAND(TickResourcePools)([](FRHICommandListImmediate& RHICmdList)
		{
			UE::RenderCore::TickResourcePools(RHICmdList);
		});
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(FApp::GetDeltaTime());
		AutomationWorker.Tick();
		FPlatformProcess::Sleep(0.01f);
	}

	// FModularTestExecutor::HandleOnTestsComplete calls RequestExitWithStatus when
	// IsRunningCommandlet() || -Unattended (see ModularTestExecutor.cpp).
	return 0;
#endif
}

#else // !WITH_MODULAR_TEST_RUNNER

UModularTestCommandlet::UModularTestCommandlet()
{
}

int32 UModularTestCommandlet::Main(const FString& Params)
{
	UE_LOGF(LogTemp, Error, "[ModularTestCommandlet] Not available in this build configuration.");
	return 1;
}

#endif // WITH_MODULAR_TEST_RUNNER
