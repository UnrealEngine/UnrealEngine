// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Starts the process the tests in this folder share: what a cook needs, without Engine, a project or an editor.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "CoreGlobals.h"
#include "Misc/App.h"
#include "Misc/Optional.h"
#include "TestRunner.h"

#include <catch2/catch_test_macros.hpp>
#define UE_MAINLOOP_PROJECT_STEPS 0
#include "MainLoopSteps.inl"

namespace UE::Cook::Tests
{

static TOptional<MainLoop::FContext> GContext;
static TOptional<MainLoop::FLoop> GLoop;

} // namespace UE::Cook::Tests

// Saving a cooked package requires the cook commandlet flag, and a memory cache keeps cooks from reading what earlier runs left in a shared one.
GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MainLoop;
	using namespace UE::Cook::Tests;

	FApp::SetProjectName(TEXT("CookerTests"));
	GContext.Emplace(TEXTVIEW("-unattended -DDC=(Memory(Type=Memory)) -NoShaderCompile -CookIncremental -ini:Editor:[CookSettings]:+IncrementalClassAllowList=/Script/CookerTests.CookTestAsset -ini:Editor:[EditorDomain]:CookAttachmentsEnabled=false"));
	GLoop.Emplace(*GContext);
	GLoop->Add(GetProcessSteps());
	GLoop->Add(GetCoreSteps());
	GLoop->Add(GetCoreUObjectSteps());
	GLoop->Require({ Steps::Config, Steps::Threads, Steps::ConsoleVariables, Steps::UObjectRegistration });
	verify(GLoop->Init());
	PRIVATE_GIsRunningCookCommandlet = true;
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::Cook::Tests;

	GLoop.Reset();
	GContext.Reset();
}

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
