// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Converters/GLTFUVDegenerateChecker.h"

TEST_CASE_NAMED(FAutoRTFMGLTFUVDegenerateCheckerTests, "AutoRTFM.GLTFUVDegenerateChecker", "[EngineFilter][ClientContext][ServerContext][CommandletContext][SupportsAutoRTFM]")
{
	FGLTFUVDegenerateChecker Converter;
	CHECK(Converter.GetOrAdd(nullptr, FGLTFIndexArray{}, 0) == -1.0f);
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
