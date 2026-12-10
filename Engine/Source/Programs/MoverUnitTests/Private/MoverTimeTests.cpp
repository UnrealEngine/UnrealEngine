// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "MoverTypes.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

namespace MoverTimeTests
{
	// Tolerance for comparing elapsed times that are computed in two different ways
	constexpr double ToleranceSeconds = 1.0e-9;

	FMoverTime MakeTime(int32 FrameCount, double TimeMs)
	{
		FMoverTime Time;
		Time.FrameCount = FrameCount;
		Time.TimeMs = TimeMs;
		return Time;
	}

	// The time at the start of a frame, when every frame lasts FrameMs and frame 0 starts at time 0
	FMoverTime MakeFrameTime(int32 FrameCount, double FrameMs)
	{
		return MakeTime(FrameCount, FrameCount * FrameMs);
	}

	FMoverTimeStep MakeTimeStep(int32 ServerFrame, double BaseSimTimeMs, float StepMs)
	{
		FMoverTimeStep TimeStep;
		TimeStep.ServerFrame = ServerFrame;
		TimeStep.BaseSimTimeMs = BaseSimTimeMs;
		TimeStep.StepMs = StepMs;
		return TimeStep;
	}
}

TEST_CASE("Mover::Time::ElapsedSecondsToMeasuresTimeMs", "[Mover][Time]")
{
	using namespace MoverTimeTests;

	constexpr double StartMs = 1000.0;
	constexpr double EndMs = 3500.0;
	constexpr double ExpectedSeconds = 2.5;

	SECTION("Both times have a frame count")
	{
		// The frame counts are deliberately at odds with the times: they play no part
		CHECK(MakeTime(10, StartMs).ElapsedSecondsTo(MakeTime(11, EndMs)) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("Neither time has a frame count")
	{
		CHECK(MakeTime(INDEX_NONE, StartMs).ElapsedSecondsTo(MakeTime(INDEX_NONE, EndMs)) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("Only the first time has a frame count")
	{
		CHECK(MakeTime(60, StartMs).ElapsedSecondsTo(MakeTime(INDEX_NONE, EndMs)) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("Only the second time has a frame count")
	{
		CHECK(MakeTime(INDEX_NONE, StartMs).ElapsedSecondsTo(MakeTime(210, EndMs)) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("The second time is the earlier one")
	{
		CHECK(MakeTime(210, EndMs).ElapsedSecondsTo(MakeTime(60, StartMs)) == Catch::Approx(-ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("A time to itself")
	{
		CHECK(MakeTime(60, StartMs).ElapsedSecondsTo(MakeTime(60, StartMs)) == 0.0);
	}
}

TEST_CASE("Mover::Time::ElapsedAgreesWithFrameCount", "[Mover][Time]")
{
	using namespace MoverTimeTests;

	// 60 Hz
	constexpr double FrameMs = 1000.0 / 60.0;
	constexpr double FrameSeconds = 1.0 / 60.0;

	// A recent start, and one after ten hours of uptime
	const int32 StartFrames[] = { 0, 137, 10 * 60 * 60 * 60 };
	const int32 ElapsedFrames[] = { 0, 1, 2, 59, 60, 61, 600, 36000 };

	for (const int32 StartFrame : StartFrames)
	{
		for (const int32 NumFrames : ElapsedFrames)
		{
			const FMoverTime Start = MakeFrameTime(StartFrame, FrameMs);
			const FMoverTime End = MakeFrameTime(StartFrame + NumFrames, FrameMs);

			// When the time in milliseconds is the frame count multiplied by the frame duration, measuring on milliseconds
			// and counting frames give the same elapsed time
			CHECK(Start.ElapsedSecondsTo(End) == Catch::Approx(Start.ElapsedSecondsTo(End, FrameSeconds)).margin(ToleranceSeconds));
			CHECK(Start.ElapsedSecondsTo(End) == Catch::Approx(NumFrames * FrameSeconds).margin(ToleranceSeconds));
		}
	}
}

TEST_CASE("Mover::Time::ElapsedAcrossOneStep", "[Mover][Time]")
{
	using namespace MoverTimeTests;

	SECTION("A fixed step")
	{
		const FMoverTimeStep TimeStep = MakeTimeStep(600, 10000.0, 20.0f);
		CHECK(TimeStep.ToStartTime().ElapsedSecondsTo(TimeStep.ToNextTime()) == Catch::Approx(0.020).margin(ToleranceSeconds));
	}

	SECTION("A step without a frame count")
	{
		const FMoverTimeStep TimeStep = MakeTimeStep(INDEX_NONE, 4321.5, 7.25f);
		CHECK(TimeStep.ToStartTime().ElapsedSecondsTo(TimeStep.ToNextTime()) == Catch::Approx(0.00725).margin(ToleranceSeconds));
	}
}

TEST_CASE("Mover::Time::ElapsedDoesNotDependOnCurrentStepDuration", "[Mover][Time]")
{
	using namespace MoverTimeTests;

	// 30 Hz. Something started on frame 300, and the current step starts 30 frames later: one second has elapsed.
	constexpr double FrameMs = 1000.0 / 30.0;
	constexpr double FrameSeconds = 1.0 / 30.0;
	constexpr int32 StartFrame = 300;
	constexpr int32 CurrentFrame = 330;
	constexpr double ExpectedSeconds = 1.0;

	const FMoverTime Start = MakeFrameTime(StartFrame, FrameMs);
	const double CurrentTimeMs = CurrentFrame * FrameMs;

	SECTION("The current step lasts one frame")
	{
		const FMoverTimeStep TimeStep = MakeTimeStep(CurrentFrame, CurrentTimeMs, static_cast<float>(FrameMs));
		CHECK(Start.ElapsedSecondsTo(TimeStep.ToStartTime()) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));

		// Counting frames agrees, given the duration of a frame
		CHECK(Start.ElapsedSecondsTo(TimeStep.ToStartTime(), FrameSeconds) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("The current step merges four frames")
	{
		// The step is named by the last frame it merges, starts where the first one starts, and lasts as long as all four
		const FMoverTimeStep TimeStep = MakeTimeStep(CurrentFrame + 3, CurrentTimeMs, static_cast<float>(4.0 * FrameMs));
		CHECK(Start.ElapsedSecondsTo(TimeStep.ToStartTime()) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));
	}

	SECTION("The current step is a prediction sample of a coarser spacing")
	{
		const FMoverTimeStep TimeStep = MakeTimeStep(CurrentFrame, CurrentTimeMs, 100.0f);
		CHECK(Start.ElapsedSecondsTo(TimeStep.ToStartTime()) == Catch::Approx(ExpectedSeconds).margin(ToleranceSeconds));

		// The samples that follow advance by their own spacing
		const FMoverTimeStep NextTimeStep = MakeTimeStep(CurrentFrame + 1, CurrentTimeMs + 100.0, 100.0f);
		CHECK(Start.ElapsedSecondsTo(NextTimeStep.ToStartTime()) == Catch::Approx(ExpectedSeconds + 0.1).margin(ToleranceSeconds));
	}
}
