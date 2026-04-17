// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFLayeringTestsModule : public IModuleInterface
{
};
IMPLEMENT_MODULE(FUAFLayeringTestsModule, UAFLayeringTests)

namespace
{
	void SetupUAFTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);
	}
	
	void TeardownUAFTests()
	{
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
