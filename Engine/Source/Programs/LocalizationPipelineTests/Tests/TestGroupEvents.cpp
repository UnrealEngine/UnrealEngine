// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestRunner.h"
#include "TestCommon/Initialization.h"

#include <catch2/catch_test_macros.hpp>

/** Brings the engine up for the whole run. The pipeline reads GConfig and resolves cultures through
 * FInternationalization, neither of which exists until this has run - and the first test to schedule a job would
 * otherwise dereference a null GConfig and surface as a segmentation fault with no indication of why. */
GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	InitAll(/*bAllowLogging*/true, /*bMultithreaded*/true);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}

LLT_MAIN
