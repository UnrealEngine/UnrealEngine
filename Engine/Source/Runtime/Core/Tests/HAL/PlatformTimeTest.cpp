// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "CoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/DateTime.h"
#include "Tests/TestHarnessAdapter.h"

TEST_CASE_NAMED(FPlatformTimeUnixTimeNanosecondsTest, "System::Core::HAL::PlatformTime::UnixTimeNanoseconds", "[ApplicationContextMask][SmokeFilter]")
{
	// FDateTime::UtcNow() can be an estimate, so the clocks only need to agree roughly.
	constexpr int64 Tolerance = 5'000'000'000;
	const int64 Expected = (FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTicks() * ETimespan::NanosecondsPerTick;
	CHECK(FMath::Abs(FPlatformTime::UnixTimeNanoseconds() - Expected) < Tolerance);
	CHECK(FMath::Abs(FGenericPlatformTime::UnixTimeNanoseconds() - Expected) < Tolerance);
}

#endif // WITH_TESTS
