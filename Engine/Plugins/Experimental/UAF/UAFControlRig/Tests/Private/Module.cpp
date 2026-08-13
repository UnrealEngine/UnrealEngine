// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFControlRigTestsModule : public IModuleInterface
{
};
IMPLEMENT_MODULE(FUAFControlRigTestsModule, UAFControlRigTests)

// When not combined, each module has its own entry point
#ifndef UAF_COMBINED_TARGET
namespace
{
	void SetupUAFControlRigTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		FModuleManager::Get().LoadModule("UAFControlRigTests");
	}
	void TeardownUAFControlRigTests()
	{
		FModuleManager::Get().UnloadModule("UAFControlRigTests");

		CleanupAll();
	}
	struct FUAFControlRigTestsGlobalSetup
	{
		FUAFControlRigTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFControlRigTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFControlRigTests);
		}
	} GUAFControlRigTestsGlobalSetup;
}
#endif
