// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "TestCommon/Initialization.h"
#include <catch2/catch_test_macros.hpp>

#include "uLang/Common/Common.h"
#include "uLang/HostServices/CoreHelpers.h"

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	InitAll(false, false);
	uLang::SSystemParams SystemParams = { ULANG_API_VERSION, &malloc, &realloc, &free, &uLang::DefaultAssertHandler, &uLang::DefaultLogMessage };
	uLang::EResult InitResult = uLang::Initialize(SystemParams);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
	GIsRunning = false;
}
