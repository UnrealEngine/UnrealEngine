// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "EngineLoopTicker.h"

#include "TestHarness.h"

namespace UE::EngineLoop
{

TEST_CASE("EngineLoop::Ticker", "[EngineLoop][Smoke]")
{
	FEngineLoopTicker Ticker;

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

} // namespace UE::EngineLoop

#endif // WITH_LOW_LEVEL_TESTS
