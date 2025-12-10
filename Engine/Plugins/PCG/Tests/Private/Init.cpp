// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#include "TestCommon/Initialization.h"

#include "catch2/catch_tag_alias_autoregistrar.hpp"
#include <catch2/catch_test_macros.hpp>

#include "SlateGlobals.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Styling/SlateWidgetStyleContainerBase.h"

//CATCH_REGISTER_TAG_ALIAS("[@PCGTests]", "[PCG]~[!benchmark]")

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	// Find the engine directory before InitAll() enables the platform file stub. Prevents warnings.
	FPlatformMisc::EngineDir();

	// Temporarily disable warnings during init
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSlate, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSlateStyle, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogStreaming, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogUObjectGlobals, ELogVerbosity::Error);

	InitAll(true, true);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
	GIsRunning = false;
}