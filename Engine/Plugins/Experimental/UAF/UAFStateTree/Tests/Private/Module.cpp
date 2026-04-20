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

namespace
{
	void SetupUAFStateTreeTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);
	}
	void TeardownUAFStateTreeTests()
	{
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
