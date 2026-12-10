// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "MainLoopFrame.h"

#include "TestHarness.h"

namespace UE::MainLoop
{

TEST_CASE("MainLoop::Limits", "[MainLoop][Smoke]")
{
	FMainLoopTicker Ticker;
	FMainLoopLimits Limits;

	SECTION("No limits are never reached")
	{
		Ticker.Tick(1000.0);
		CHECK(!Limits.IsReached(Ticker));
	}

	SECTION("Frame limit is reached once it is passed")
	{
		Limits.MaxFrames = 2;
		Ticker.Tick(0.0);
		Ticker.Tick(0.0);
		CHECK(!Limits.IsReached(Ticker));
		Ticker.Tick(0.0);
		CHECK(Limits.IsReached(Ticker));
	}

	SECTION("A negative time limit is reached at once")
	{
		Limits.MaxSeconds = -1.0;
		CHECK(Limits.IsReached(Ticker));
	}

	SECTION("Time limit is reached once it is passed")
	{
		Limits.MaxSeconds = 1.0;
		Ticker.Tick(1.0);
		CHECK(!Limits.IsReached(Ticker));
		Ticker.Tick(0.5);
		CHECK(Limits.IsReached(Ticker));
	}

	SECTION("Either limit is enough")
	{
		Limits.MaxSeconds = 10.0;
		Limits.MaxFrames = 1;
		Ticker.Tick(0.5);
		Ticker.Tick(0.5);
		CHECK(Limits.IsReached(Ticker));
	}
}

} // namespace UE::MainLoop

#endif // WITH_LOW_LEVEL_TESTS
