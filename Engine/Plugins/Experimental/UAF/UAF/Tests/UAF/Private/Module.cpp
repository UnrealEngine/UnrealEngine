// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#include "TestRunner.h"

class FUAFTestsModule : public IModuleInterface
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
IMPLEMENT_MODULE(FUAFTestsModule, UAFTests)

// When not combined, each module has its own entry point
#ifndef UAF_COMBINED_TARGET
namespace
{
	void SetupUAFTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		FModuleManager::Get().LoadModule("UAFTests");
	}
	void TeardownUAFTests()
	{
		FModuleManager::Get().UnloadModule("UAFTests");

		CleanupAll();
	}
	struct FUAFTestsGlobalSetup
	{
		FUAFTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFTests);
		}
	} GUAFTestsGlobalSetup;
}
#else
// When combined, we have a single entry point where we load the merged modules manually
namespace
{
	void SetupUAFTests()
	{
		InitAll(/*bAllowLogging=*/false, /*bMultithreaded=*/false);

		// Load our merged modules manually
		FModuleManager::Get().LoadModule("UAFTests");
		FModuleManager::Get().LoadModule("UAFAnimNodeTests");
		FModuleManager::Get().LoadModule("UAFAnimGraphTests");
		FModuleManager::Get().LoadModule("UAFChooserTests");
		FModuleManager::Get().LoadModule("UAFControlRigTests");
		FModuleManager::Get().LoadModule("UAFLayeringTests");
		FModuleManager::Get().LoadModule("UAFMassTests");
		FModuleManager::Get().LoadModule("UAFMirroringTests");
		FModuleManager::Get().LoadModule("UAFPoseSearchTests");
		FModuleManager::Get().LoadModule("UAFStateTreeTests");
		FModuleManager::Get().LoadModule("UAFWarpingTests");
	}
	void TeardownUAFTests()
	{
		FModuleManager::Get().UnloadModule("UAFTests");
		FModuleManager::Get().UnloadModule("UAFAnimNodeTests");
		FModuleManager::Get().UnloadModule("UAFAnimGraphTests");
		FModuleManager::Get().UnloadModule("UAFChooserTests");
		FModuleManager::Get().UnloadModule("UAFControlRigTests");
		FModuleManager::Get().UnloadModule("UAFLayeringTests");
		FModuleManager::Get().UnloadModule("UAFMassTests");
		FModuleManager::Get().UnloadModule("UAFMirroringTests");
		FModuleManager::Get().UnloadModule("UAFPoseSearchTests");
		FModuleManager::Get().UnloadModule("UAFStateTreeTests");
		FModuleManager::Get().UnloadModule("UAFWarpingTests");

		CleanupAll();
	}
	struct FUAFTestsGlobalSetup
	{
		FUAFTestsGlobalSetup()
		{
			FTestDelegates::GetGlobalSetup().BindStatic(&SetupUAFTests);
			FTestDelegates::GetGlobalTeardown().BindStatic(&TeardownUAFTests);
		}
	} GUAFTestsGlobalSetup;
}
#endif
