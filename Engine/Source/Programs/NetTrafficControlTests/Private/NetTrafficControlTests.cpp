// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "TestCommon/Initialization.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	FCommandLine::Append(TEXT(" -nullrhi -unattended"));

	{
		FPlatformMisc::EngineDir(); // before InitAll() enables the platform file stub, which would warn

		InitAll(true, true);
	}

}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}
