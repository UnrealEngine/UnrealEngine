// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Starts the process the tests in this folder share: the object system and the target platforms, without Engine, an RHI or
// a render thread.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "DataDrivenShaderPlatformInfo.h"
#include "DerivedDataCache.h"
#include "Misc/Optional.h"
#include "TestRunner.h"
#include "Tests/WarnFilterScope.h"

#include <catch2/catch_test_macros.hpp>
#define UE_MAINLOOP_PROJECT_STEPS 0
#include "MainLoopSteps.inl"

namespace UE::MeshBuilder::Tests
{

static TOptional<MainLoop::FContext> GContext;
static TOptional<MainLoop::FLoop> GLoop;

} // namespace UE::MeshBuilder::Tests

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MainLoop;
	using namespace UE::MeshBuilder::Tests;

	// Committing a mesh description writes to the derived data cache. This process has none of the modules that the
	// configured cache stores need, so it logs that and uses a memory cache. Without the option it would exit instead.
	GContext.Emplace(TEXTVIEW("-unattended -DDC-ForceMemoryCache"));
	GLoop.Emplace(*GContext);
	GLoop->Add(GetProcessSteps());
	GLoop->Add(GetCoreSteps());
	GLoop->Add(GetCoreUObjectSteps());
	GLoop->Require({ Steps::FileSystem, Steps::Config, Steps::Threads, Steps::ConsoleVariables, Steps::UObjectRegistration });
	verify(GLoop->Init());

	// What RHIInit reads before the first shader platform query. The derived data key asks what the target platform supports.
	FGenericDataDrivenShaderPlatformInfo::Initialize();

	// Creates the cache here, where its lines about the missing stores and the memory cache are expected
	const FExpectedLogScope ExpectedWarnings(TEXT("LogDerivedDataCache"), ELogVerbosity::Warning, TEXT("cache graph 'Default'"), FExpectedLogCount::AnyNumber());
	const FExpectedLogScope ExpectedError(TEXT("LogDerivedDataCache"), ELogVerbosity::Error, TEXT("Creating a memory cache as a fallback"), FExpectedLogCount::AnyNumber());
	UE::DerivedData::GetCache();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MeshBuilder::Tests;

	GLoop.Reset();
	GContext.Reset();
}

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
