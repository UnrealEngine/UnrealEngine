// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFStateTreeTestsModule : public IModuleInterface
{
};
IMPLEMENT_MODULE(FUAFStateTreeTestsModule, UAFStateTreeTests)

// When not combined, each module has its own entry point
#ifndef UAF_COMBINED_TARGET
namespace
{
	void SetupUAFStateTreeTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		FModuleManager::Get().LoadModule("UAFStateTreeTests");
	}
	void TeardownUAFStateTreeTests()
	{
		FModuleManager::Get().UnloadModule("UAFStateTreeTests");

		CleanupAll();
	}
	struct FUAFStateTreeTestsGlobalSetup
	{
		FUAFStateTreeTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFStateTreeTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFStateTreeTests);
		}
	} GUAFStateTreeTestsGlobalSetup;
}
#endif
