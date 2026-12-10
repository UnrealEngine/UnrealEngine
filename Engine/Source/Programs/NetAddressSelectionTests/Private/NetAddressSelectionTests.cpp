// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/EngineBaseTypes.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "TestCommon/Initialization.h"
#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	FCommandLine::Append(TEXT(" -nullrhi -unattended"));
	{
		// Before InitAll() enables the platform file stub, which would warn.
		FPlatformMisc::EngineDir();
		InitAll(true, true);
	}

	// The platform file stub hides BaseEngine.ini, and FURL rejects every URL while [URL] Protocol is empty.
	GConfig->SetString(TEXT("URL"), TEXT("Protocol"), TEXT("unreal"), GEngineIni);
	GConfig->SetString(TEXT("URL"), TEXT("Name"), TEXT("Player"), GEngineIni);
	GConfig->SetString(TEXT("URL"), TEXT("SaveExt"), TEXT("usa"), GEngineIni);
	GConfig->SetString(TEXT("URL"), TEXT("Port"), TEXT("7777"), GEngineIni);
	// The cached defaults, read by tests before their first parse would have loaded them.
	FURL::StaticInit();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}
