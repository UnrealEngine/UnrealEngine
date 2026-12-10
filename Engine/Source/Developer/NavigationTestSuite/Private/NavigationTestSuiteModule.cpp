// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "NavMeshTestWorld.h"

#define LOCTEXT_NAMESPACE "NavigationTest"

class FNavigationTestSuiteModule : public IModuleInterface
{
public:
	virtual void ShutdownModule() override
	{
#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
		// The automation session can end without its after-all-tests event, for example when the editor quits mid-run.
		UE::Navigation::NavMeshTestUtils::ResetSharedNavMeshTestEnvironment();
#endif
	}
};

IMPLEMENT_MODULE(FNavigationTestSuiteModule, NavigationTestSuite)

#undef LOCTEXT_NAMESPACE
