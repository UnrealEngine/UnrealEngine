// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "UObject/DevObjectVersion.h"

TEST_CASE_NAMED(FAutoRTFMDevObjectVersionSystemGuidTests, "AutoRTFM.DevObjectVersion.SystemGuid", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	const FGuid SystemGuid = FDevSystemGuids::GetSystemGuid(FDevSystemGuids::Get().GLOBALSHADERMAP_DERIVEDDATA_VER);
	CHECK(SystemGuid.IsValid());
}

#endif // WITH_DEV_AUTOMATION_TESTS
