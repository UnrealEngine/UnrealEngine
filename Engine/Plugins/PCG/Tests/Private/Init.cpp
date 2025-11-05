// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#include "TestCommon/Initialization.h"

#include "catch2/catch_tag_alias_autoregistrar.hpp"
#include <catch2/catch_test_macros.hpp>

//CATCH_REGISTER_TAG_ALIAS("[@PCGTests]", "[PCG]~[!benchmark]")

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	// Find the engine directory before InitAll() enables the platform file stub. Prevents warnings.
	FPlatformMisc::EngineDir();

	InitAll(true, true);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
	GIsRunning = false;
}