// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "UObject/DevObjectVersion.h"

TEST_CASE_NAMED(FAutoRTFMDevObjectVersionSystemGuidTests, "AutoRTFM.DevObjectVersion.SystemGuid", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	const FGuid SystemGuid = FDevSystemGuids::GetSystemGuid(FDevSystemGuids::Get().GLOBALSHADERMAP_DERIVEDDATA_VER);
	CHECK(SystemGuid.IsValid());
}

#endif // WITH_DEV_AUTOMATION_TESTS
