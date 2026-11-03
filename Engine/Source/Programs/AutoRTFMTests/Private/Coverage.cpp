// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestsReloadable.h"
#include "Catch2Includes.h"
#include "HAL/Platform.h"
#include "Modules/ModuleManager.h"

// Coverage tests look these functions up by name, so they have C linkage and are
// never inlined.

// Always runs in closed context, so it is always covered.
extern "C" FORCENOINLINE void AutoRTFMTestsCoverageCalled(int* Value)
{
	*Value += 1;
}

// Never called, so it is never covered.
extern "C" FORCENOINLINE void AutoRTFMTestsCoverageNeverCalled(int* Value)
{
	*Value += 2;
}

TEST_CASE("Coverage.ClosedCall")
{
	int Value = 0;
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFMTestsCoverageCalled(&Value);
	});
	REQUIRE(1 == Value);
}

// Loads the AutoRTFMTestsReloadable module, calls one function of it in closed
// context, unloads it, and does the same with another function after loading it
// again. The second load's coverage file has to keep the first load's mark, so a
// coverage build reports both functions covered. In a modular build the module
// is an image of its own, which the startup count shows really was unloaded. A
// monolithic build links the module into the program, and a build that merges
// modules keeps the merged library loaded, so in both the module's code stays
// resident and only the module object is recreated.
TEST_CASE("Coverage.Reload")
{
	const TCHAR* const Name = TEXT("AutoRTFMTestsReloadable");
	int Value = 0;

	IAutoRTFMTestsReloadable& FirstLoad = FModuleManager::LoadModuleChecked<IAutoRTFMTestsReloadable>(Name);
	REQUIRE(1 == FirstLoad.StartupCount());
	AutoRTFM::Testing::Commit([&]
	{
		FirstLoad.CoverageFirst(&Value);
	});

	// Unloading in closed context would wait for the transaction to commit, so
	// both unloads happen outside one.
	REQUIRE(FModuleManager::Get().UnloadModule(Name));

	IAutoRTFMTestsReloadable& SecondLoad = FModuleManager::LoadModuleChecked<IAutoRTFMTestsReloadable>(Name);
#if IS_MONOLITHIC || UE_MERGED_MODULES
	REQUIRE(2 == SecondLoad.StartupCount());
#else
	REQUIRE(1 == SecondLoad.StartupCount());
#endif
	AutoRTFM::Testing::Commit([&]
	{
		SecondLoad.CoverageSecond(&Value);
	});
	REQUIRE(FModuleManager::Get().UnloadModule(Name));

	REQUIRE(3 == Value);
}
