// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceAccumulator.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

/** Pure accumulator arithmetic, no world, physics or driver; ApplicationContextMask so it also runs in game, commandlet and CI. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceAccumulatorTest, "Cadence.Accumulator",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceAccumulatorTest::RunTest(const FString& Parameters)
{
	constexpr double Step = 1.0 / 30.0;
	constexpr int32 MaxSubsteps = 8;
	constexpr double Tolerance = 1e-9;

	{
		const FCadenceSubstepResult R = CadenceComputeSubsteps(0.0, Step, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("one step of wall clock runs one sub-tick"), R.NumSubticks, 1);
		TestTrue(TEXT("and leaves nothing carried"), FMath::IsNearlyZero(R.UnspentTime, Tolerance));
		TestFalse(TEXT("and does not clamp"), R.bClamped);
	}

	{
		const FCadenceSubstepResult R = CadenceComputeSubsteps(0.0, Step * 0.4, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("a partial step runs no sub-tick"), R.NumSubticks, 0);
		TestTrue(TEXT("and carries the whole partial step forward"), FMath::IsNearlyEqual(R.UnspentTime, Step * 0.4, Tolerance));
		TestFalse(TEXT("and does not clamp"), R.bClamped);
	}

	{
		const FCadenceSubstepResult First = CadenceComputeSubsteps(0.0, Step * 0.6, 1.0, Step, MaxSubsteps);
		const FCadenceSubstepResult Second = CadenceComputeSubsteps(First.UnspentTime, Step * 0.6, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("two 0.6-step frames run one sub-tick between them"), Second.NumSubticks, 1);
		TestTrue(TEXT("and carry the 0.2 remainder"), FMath::IsNearlyEqual(Second.UnspentTime, Step * 0.2, Tolerance));
	}

	/** Dilation modulates the COUNT and never the step: the whole design premise. */
	{
		const FCadenceSubstepResult Fast = CadenceComputeSubsteps(0.0, Step * 2.0, 2.0, Step, MaxSubsteps);
		TestEqual(TEXT("dilation 2.0 doubles the sub-tick count"), Fast.NumSubticks, 4);

		const FCadenceSubstepResult Slow = CadenceComputeSubsteps(0.0, Step * 4.0, 0.5, Step, MaxSubsteps);
		TestEqual(TEXT("dilation 0.5 halves the sub-tick count"), Slow.NumSubticks, 2);

		/** Per-step dt is an input, never an output; result only reports count and carry. */
		TestTrue(TEXT("the carry is always less than one step when unclamped"), Fast.UnspentTime < Step + Tolerance);
	}

	/** Dilation of exactly 1 on the server must be a no-op. */
	{
		const FCadenceSubstepResult R = CadenceComputeSubsteps(0.0, Step * 3.0, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("undilated time runs one sub-tick per step"), R.NumSubticks, 3);
	}

	/** The clamp caps the count and bounds the carry instead of zeroing it. */
	{
		const FCadenceSubstepResult R = CadenceComputeSubsteps(0.0, Step * 20.0, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("the clamp caps the sub-tick count"), R.NumSubticks, MaxSubsteps);
		TestTrue(TEXT("the clamp is reported"), R.bClamped);

		TestTrue(TEXT("the carry is capped at one full burst, not zeroed"),
			FMath::IsNearlyEqual(R.UnspentTime, Step * MaxSubsteps, 1e-6));
		TestTrue(TEXT("only the excess beyond a full burst is discarded"),
			FMath::IsNearlyEqual(R.DiscardedSeconds, Step * 4.0, 1e-6));
	}

	/** A TRANSIENT hitch is fully recovered: nothing discarded and the carry drains. */
	{
		const FCadenceSubstepResult Hitch = CadenceComputeSubsteps(0.0, 0.5, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("the hitch frame runs a full burst"), Hitch.NumSubticks, MaxSubsteps);
		TestTrue(TEXT("and a recoverable hitch discards NOTHING"), FMath::IsNearlyZero(Hitch.DiscardedSeconds, Tolerance));

		const FCadenceSubstepResult Next = CadenceComputeSubsteps(Hitch.UnspentTime, 1.0 / 60.0, 1.0, Step, MaxSubsteps);
		TestTrue(TEXT("the following frame runs the remaining backlog"), Next.NumSubticks >= 7);
		TestTrue(TEXT("and the carry is back under one step"), Next.UnspentTime < Step + Tolerance);
		TestTrue(TEXT("with nothing lost across the whole recovery"), FMath::IsNearlyZero(Next.DiscardedSeconds, Tolerance));

		/** The property that matters: total sub-ticks over hitch and recovery account for all real time. */
		const int32 TotalRun = Hitch.NumSubticks + Next.NumSubticks;
		const int32 Owed = (int32)((0.5 + 1.0 / 60.0) / Step);
		TestEqual(TEXT("every frame of the hitch is eventually simulated"), TotalRun, Owed);
	}

	/** Sustained overload saturates the carry rather than growing it without limit. */
	{
		double Unspent = 0.0;
		double TotalDiscarded = 0.0;
		for (int32 Frame = 0; Frame < 100; ++Frame)
		{
			const FCadenceSubstepResult R = CadenceComputeSubsteps(Unspent, Step * MaxSubsteps * 2.0, 1.0, Step, MaxSubsteps);
			Unspent = R.UnspentTime;
			TotalDiscarded += R.DiscardedSeconds;
			TestTrue(TEXT("sustained overload clamps every frame"), R.bClamped);
			TestTrue(TEXT("and the carry never exceeds one full burst"), Unspent <= Step * MaxSubsteps + 1e-6);
		}
		TestTrue(TEXT("sustained overload does discard time - it is genuinely unrecoverable"), TotalDiscarded > 0.0);
	}

	/** A frame that lands exactly on the cap must NOT report a clamp. */
	{
		const FCadenceSubstepResult R = CadenceComputeSubsteps(0.0, Step * MaxSubsteps, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("exactly MaxSubsteps runs MaxSubsteps"), R.NumSubticks, MaxSubsteps);
		TestFalse(TEXT("and is not a clamp - the boundary is inclusive"), R.bClamped);
		TestTrue(TEXT("and discards nothing"), FMath::IsNearlyZero(R.DiscardedSeconds, Tolerance));
	}

	/** A zero-length frame changes nothing. */
	{
		const FCadenceSubstepResult R = CadenceComputeSubsteps(Step * 0.5, 0.0, 1.0, Step, MaxSubsteps);
		TestEqual(TEXT("a zero delta runs nothing"), R.NumSubticks, 0);
		TestTrue(TEXT("and preserves the existing carry exactly"), FMath::IsNearlyEqual(R.UnspentTime, Step * 0.5, Tolerance));
	}

	/** Long-run conservation: over many frames, sub-ticks track real time and carry stays bounded. */
	{
		constexpr double FrameTime = 1.0 / 72.0;
		double Unspent = 0.0;
		int32 TotalSubticks = 0;
		for (int32 Frame = 0; Frame < 300; ++Frame)
		{
			const FCadenceSubstepResult R = CadenceComputeSubsteps(Unspent, FrameTime, 1.0, Step, MaxSubsteps);
			Unspent = R.UnspentTime;
			TotalSubticks += R.NumSubticks;
			TestFalse(TEXT("a 72 fps frame at a 30 Hz step never clamps"), R.bClamped);
		}

		/** Rounded: the exact quotient is a whole number of steps, which truncation can land one below. */
		const int32 Expected = FMath::RoundToInt32((300.0 * FrameTime) / Step);
		TestTrue(TEXT("sub-ticks track real time over a long run"), TotalSubticks == Expected || TotalSubticks == Expected - 1);
		TestTrue(TEXT("and the carry stays bounded by one step"), Unspent >= 0.0 && Unspent < Step + Tolerance);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
