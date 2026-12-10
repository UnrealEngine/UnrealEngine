// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "MainLoopTicker.h"

#include "TestHarness.h"

namespace UE::MainLoop
{

TEST_CASE("MainLoop::Ticker", "[MainLoop][Smoke]")
{
	FMainLoopTicker Ticker;

	SECTION("Starts empty")
	{
		CHECK(Ticker.GetFrameCount() == 0);
		CHECK(Ticker.GetElapsedSeconds() == 0.0);
		CHECK(Ticker.GetAverageFrameSeconds() == 0.0);
	}

	SECTION("Accumulates frames and time")
	{
		Ticker.Tick(0.25);
		Ticker.Tick(0.75);
		CHECK(Ticker.GetFrameCount() == 2);
		CHECK(Ticker.GetElapsedSeconds() == 1.0);
		CHECK(Ticker.GetAverageFrameSeconds() == 0.5);
	}

	SECTION("Clamps negative deltas")
	{
		Ticker.Tick(-1.0);
		CHECK(Ticker.GetFrameCount() == 1);
		CHECK(Ticker.GetElapsedSeconds() == 0.0);
	}

	SECTION("Reset clears state")
	{
		Ticker.Tick(1.0);
		Ticker.Reset();
		CHECK(Ticker.GetFrameCount() == 0);
		CHECK(Ticker.GetElapsedSeconds() == 0.0);
	}
}

} // namespace UE::MainLoop

#endif // WITH_LOW_LEVEL_TESTS
