// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFAnimNodeTestsModule : public IModuleInterface
{
};
IMPLEMENT_MODULE(FUAFAnimNodeTestsModule, UAFAnimNodeTests)

namespace
{
	void SetupUAFAnimNodeTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);
	}
	void TeardownUAFAnimNodeTests()
	{
		CleanupAll();
	}
	struct FUAFAnimNodeTestsGlobalSetup
	{
		FUAFAnimNodeTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFAnimNodeTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFAnimNodeTests);
		}
	} GUAFAnimNodeTestsGlobalSetup;
}
