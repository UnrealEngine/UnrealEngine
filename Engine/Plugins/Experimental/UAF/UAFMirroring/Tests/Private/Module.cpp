// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFMirroringTestsModule : public IModuleInterface
{
};
IMPLEMENT_MODULE(FUAFMirroringTestsModule, UAFMirroringTests)

// When not combined, each module has its own entry point.
#ifndef UAF_COMBINED_TARGET
namespace
{
	void SetupUAFMirroringTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		FModuleManager::Get().LoadModule("UAFMirroringTests");
	}
	void TeardownUAFMirroringTests()
	{
		FModuleManager::Get().UnloadModule("UAFMirroringTests");

		CleanupAll();
	}
	struct FUAFMirroringTestsGlobalSetup
	{
		FUAFMirroringTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFMirroringTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFMirroringTests);
		}
	} GUAFMirroringTestsGlobalSetup;
}
#endif
