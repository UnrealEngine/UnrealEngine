// Copyright Epic Games, Inc. All Rights Reserved.

/**
 * Event initializers for all implcit tests.
 * Initializes common systems that match conditional compilation (UObject, ApplicationCore, Engine, Editor systems etc.)
 * Will be included even if the implcit tests are selectively build by the LLT freamework with a module subset.
 */

#if IMPLICIT_TESTS_TARGET && !UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "TestCommon/Initialization.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	InitAll(true, true);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}

#endif // IMPLICIT_TESTS_TARGET && !UE_LLT_WITH_OWN_TEST_INITIALIZATION
