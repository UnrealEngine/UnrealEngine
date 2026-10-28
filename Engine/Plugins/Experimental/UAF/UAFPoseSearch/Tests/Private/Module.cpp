// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFPoseSearchTestsModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		FModuleManager::Get().LoadModule("UAF");
	}

	virtual void ShutdownModule() override
	{
		FModuleManager::Get().UnloadModule("UAF");
	}
};
IMPLEMENT_MODULE(FUAFPoseSearchTestsModule, UAFPoseSearchTests)

// When not combined, each module has its own entry point
#ifndef UAF_COMBINED_TARGET
namespace
{
	void SetupUAFPoseSearchTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		FModuleManager::Get().LoadModule("UAFPoseSearchTests");
	}
	void TeardownUAFPoseSearchTests()
	{
		FModuleManager::Get().UnloadModule("UAFPoseSearchTests");

		CleanupAll();
	}
	struct FUAFPoseSearchTestsGlobalSetup
	{
		FUAFPoseSearchTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFPoseSearchTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFPoseSearchTests);
		}
	} GUAFPoseSearchTestsGlobalSetup;
}
#endif
