// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestCommon/Initialization.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	// The callback lifetime tests dispatch from worker threads and drain the game thread through the task graph.
	InitAll(true, true);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}
