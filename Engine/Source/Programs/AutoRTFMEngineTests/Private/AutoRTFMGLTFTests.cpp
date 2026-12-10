// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Converters/GLTFUVDegenerateChecker.h"

TEST_CASE_NAMED(FAutoRTFMGLTFUVDegenerateCheckerTests, "AutoRTFM.GLTFUVDegenerateChecker", "[EngineFilter][ClientContext][ServerContext][CommandletContext][SupportsAutoRTFM]")
{
	FGLTFUVDegenerateChecker Converter;
	CHECK(Converter.GetOrAdd(nullptr, FGLTFIndexArray{}, 0) == -1.0f);
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
