// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Backends/ChaosMoverTime.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

namespace ChaosMoverTimeTests
{
	// Duration of a 60 Hz fixed step
	constexpr double FixedStepMs = 1000.0 / 60.0;

	// Tolerance for comparing times that are computed in two different ways
	constexpr double ToleranceMs = 1.0e-6;

	// A machine stepping a fixed step solver. Its frame count and its solver time are its own. Its tick offset maps its
	// frames onto the server's frames, and is zero on the server.
	struct FTestMachine
	{
		int32 LocalFrame = 0;
		int32 TickOffset = 0;
		double SolverTimeMs = 0.0;

		int32 GetServerFrame() const
		{
			return LocalFrame + TickOffset;
		}

		// Mover time at the start of the step the machine is about to take
		double GetMoverTimeMs() const
		{
			return UE::ChaosMover::GetStepBaseSimTimeMs(SolverTimeMs, FixedStepMs, GetServerFrame(), FixedStepMs);
		}

		// The solver adds the step duration to its time on every step
		void Step()
		{
			++LocalFrame;
			SolverTimeMs += FixedStepMs;
		}
	};

	// Mover time at the start of a step of the fixed duration
	double GetFixedStepTimeMs(int32 ServerFrame)
	{
		return UE::ChaosMover::GetStepBaseSimTimeMs(0.0, FixedStepMs, ServerFrame, FixedStepMs);
	}
}

TEST_CASE("ChaosMover::Time::SameServerFrameHasSameTimeOnEveryMachine", "[ChaosMover][Time]")
{
	using namespace ChaosMoverTimeTests;

	// The client starts its solver while the server is on frame 38, so its local frames are 38 behind the server's
	constexpr int32 ClientTickOffset = 38;

	FTestMachine Server;
	for (int32 Frame = 0; Frame < ClientTickOffset; ++Frame)
	{
		Server.Step();
	}

	FTestMachine Client;
	Client.TickOffset = ClientTickOffset;

	for (int32 Step = 0; Step < 600; ++Step)
	{
		REQUIRE(Client.GetServerFrame() == Server.GetServerFrame());

		// Both machines compute the time from the same frame, so the times are identical and not merely close
		CHECK(Client.GetMoverTimeMs() == Server.GetMoverTimeMs());

		// The client's mover time is ahead of its own solver time by the tick offset
		CHECK(Client.GetMoverTimeMs() - Client.SolverTimeMs == Catch::Approx(ClientTickOffset * FixedStepMs).margin(ToleranceMs));

		Server.Step();
		Client.Step();
	}
}

TEST_CASE("ChaosMover::Time::WithoutTickOffsetIsLocalTime", "[ChaosMover][Time]")
{
	using namespace ChaosMoverTimeTests;

	// A server, a standalone game, or a client that does not know its tick offset yet
	FTestMachine Machine;

	for (int32 Step = 0; Step < 10000; ++Step)
	{
		CHECK(Machine.GetMoverTimeMs() == Catch::Approx(Machine.SolverTimeMs).margin(ToleranceMs));
		Machine.Step();
	}
}

TEST_CASE("ChaosMover::Time::StepsFollowEachOther", "[ChaosMover][Time]")
{
	using namespace ChaosMoverTimeTests;

	constexpr int32 FirstFrame = 123456;

	for (int32 Frame = FirstFrame; Frame < FirstFrame + 1000; ++Frame)
	{
		// A step ends where the next one starts
		CHECK(GetFixedStepTimeMs(Frame) + FixedStepMs == Catch::Approx(GetFixedStepTimeMs(Frame + 1)).margin(ToleranceMs));
	}
}

TEST_CASE("ChaosMover::Time::MergedResimulationStepKeepsItsPlace", "[ChaosMover][Time]")
{
	using namespace ChaosMoverTimeTests;

	constexpr int32 FirstMergedFrame = 5000;

	for (int32 NumMergedFrames = 1; NumMergedFrames <= 8; ++NumMergedFrames)
	{
		// The merged step is named by the last frame it merges and lasts as long as all of them together
		const int32 LastMergedFrame = FirstMergedFrame + NumMergedFrames - 1;
		const double MergedStepMs = NumMergedFrames * FixedStepMs;
		const double MergedStepTimeMs = UE::ChaosMover::GetStepBaseSimTimeMs(0.0, MergedStepMs, LastMergedFrame, FixedStepMs);

		// It starts where the first frame it merges started
		CHECK(MergedStepTimeMs == Catch::Approx(GetFixedStepTimeMs(FirstMergedFrame)).margin(ToleranceMs));

		// It ends where the frame after the last one it merges starts
		CHECK(MergedStepTimeMs + MergedStepMs == Catch::Approx(GetFixedStepTimeMs(LastMergedFrame + 1)).margin(ToleranceMs));
	}
}

TEST_CASE("ChaosMover::Time::MergedResimulationCoversTheSameTimeline", "[ChaosMover][Time]")
{
	using namespace ChaosMoverTimeTests;

	// A resimulation replays frames 2000 to 2019 in steps that merge different numbers of frames
	constexpr int32 FirstResimFrame = 2000;
	const int32 NumMergedFramesPerStep[] = { 4, 1, 3, 8, 2, 1, 1 };

	int32 NextFrame = FirstResimFrame;
	double ExpectedStartTimeMs = GetFixedStepTimeMs(FirstResimFrame);
	for (const int32 NumMergedFrames : NumMergedFramesPerStep)
	{
		const int32 LastMergedFrame = NextFrame + NumMergedFrames - 1;
		const double MergedStepMs = NumMergedFrames * FixedStepMs;
		const double MergedStepTimeMs = UE::ChaosMover::GetStepBaseSimTimeMs(0.0, MergedStepMs, LastMergedFrame, FixedStepMs);

		// Each step starts where the previous one ended
		CHECK(MergedStepTimeMs == Catch::Approx(ExpectedStartTimeMs).margin(ToleranceMs));

		ExpectedStartTimeMs = MergedStepTimeMs + MergedStepMs;
		NextFrame = LastMergedFrame + 1;
	}

	// The resimulation ends where the first frame after it starts
	REQUIRE(NextFrame == FirstResimFrame + 20);
	CHECK(ExpectedStartTimeMs == Catch::Approx(GetFixedStepTimeMs(NextFrame)).margin(ToleranceMs));
}

TEST_CASE("ChaosMover::Time::AccurateAfterHoursOfUptime", "[ChaosMover][Time]")
{
	using namespace ChaosMoverTimeTests;

	// Ten hours at 60 Hz
	constexpr int32 Frame = 10 * 60 * 60 * 60;
	constexpr double ExpectedTimeMs = 10.0 * 60.0 * 60.0 * 1000.0;

	CHECK(GetFixedStepTimeMs(Frame) == Catch::Approx(ExpectedTimeMs).margin(ToleranceMs));
}

TEST_CASE("ChaosMover::Time::WithoutFixedStepIsSolverTime", "[ChaosMover][Time]")
{
	constexpr double SolverTimeMs = 98765.4321;
	constexpr double StepMs = 7.25;
	constexpr double NoFixedStepMs = 0.0;

	// The frame plays no part in the time when the solver has no fixed step
	CHECK(UE::ChaosMover::GetStepBaseSimTimeMs(SolverTimeMs, StepMs, 0, NoFixedStepMs) == SolverTimeMs);
	CHECK(UE::ChaosMover::GetStepBaseSimTimeMs(SolverTimeMs, StepMs, 4242, NoFixedStepMs) == SolverTimeMs);
}
