// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Catch2 global group bootstrap for the ProtoCore wire-compatibility tests.
// This target does not link the engine or CoreUObject, so the minimal
// platform-file-stub initialization (matching MathCoreTests) is all that is
// required for FString / UTF-8 conversion and TArray allocation to work.

#include "TestCommon/Initialization.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	UsePlatformFileStubIfRequired();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupLocalization();
}
