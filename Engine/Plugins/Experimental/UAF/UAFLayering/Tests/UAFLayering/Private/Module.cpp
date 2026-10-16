// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFLayeringTestsModule : public IModuleInterface
{
	// Evaluating AnimOps needs the value runtime registry the UAF module owns
	virtual void StartupModule() override
	{
		FModuleManager::Get().LoadModule("UAF");
	}

	virtual void ShutdownModule() override
	{
		FModuleManager::Get().UnloadModule("UAF");
	}
};
IMPLEMENT_MODULE(FUAFLayeringTestsModule, UAFLayeringTests)

// When not combined, each module has its own entry point
#ifndef UAF_COMBINED_TARGET
namespace
{
	void SetupUAFTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		FModuleManager::Get().LoadModule("UAFLayeringTests");
	}
	
	void TeardownUAFTests()
	{
		FModuleManager::Get().UnloadModule("UAFLayeringTests");

		CleanupAll();
	}
	
	struct FUAFLayeringTestsGlobalSetup
	{
		FUAFLayeringTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFTests);
		}
	} GUAFLayeringTestsGlobalSetup;
}
#endif
