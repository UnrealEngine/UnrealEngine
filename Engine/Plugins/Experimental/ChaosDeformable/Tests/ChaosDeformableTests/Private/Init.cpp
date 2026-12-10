// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableTestHelpers.h"

#include "Logging/LogScopedVerbosityOverride.h"
#include "TestCommon/Initialization.h"

// Pull in the log category declarations for below overrides
#include "SlateGlobals.h"
#include "Styling/SlateWidgetStyleContainerBase.h"

#include "catch2/catch_tag_alias_autoregistrar.hpp"

CATCH_REGISTER_TAG_ALIAS("[@ChaosDeformableTests]", "[Dataflow]~[!benchmark]")
CATCH_REGISTER_TAG_ALIAS("[@DataflowBenchmarks]", "[Dataflow][!benchmark]")

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	// Find the engine directory before InitAll() enables the platform file stub. Prevents warnings.
	FPlatformMisc::EngineDir();

	// Temporarily disable warnings during init
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSlate, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSlateStyle, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogUObjectGlobals, ELogVerbosity::Error);

	InitAll(true, true);

	// Flip to true to disable ISPC for debugging
	constexpr bool bDisableISPC = false;
	if (bDisableISPC)
	{
		ChaosDeformableTests::SetISPC(false);
	}
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
	GIsRunning = false;
}