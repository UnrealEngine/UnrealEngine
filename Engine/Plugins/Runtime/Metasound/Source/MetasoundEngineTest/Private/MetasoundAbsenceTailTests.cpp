// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundAbsenceTail.h"

#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "MetasoundOperatorSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::AbsenceTail::Test
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsenceTailGateTest,
		"Audio.Metasound.AbsenceTail.Gate",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsenceTailGateTest::RunTest(const FString&)
	{
		// 8 is the 64-frame biquad count, so the counting loops below run more than once.
		for (const int32 RequiredQuietBlocks : { 1, 2, 8 })
		{
			FTailGate Gate(RequiredQuietBlocks);

			// Quiet state doesn't count while input is present.
			UTEST_FALSE("Present input never goes absent", Gate.ShouldGoAbsent(false, true));

			// A loud block between quiet ones restarts the count.
			for (int32 Block = 1; Block < RequiredQuietBlocks; ++Block)
			{
				UTEST_FALSE("Not enough quiet blocks yet", Gate.ShouldGoAbsent(true, true));
			}
			UTEST_FALSE("A loud block restarts the count", Gate.ShouldGoAbsent(true, false));
			for (int32 Block = 1; Block < RequiredQuietBlocks; ++Block)
			{
				UTEST_FALSE("Counting again from zero", Gate.ShouldGoAbsent(true, true));
			}
			UTEST_TRUE(*FString::Printf(TEXT("Absent after %d quiet blocks"), RequiredQuietBlocks), Gate.ShouldGoAbsent(true, true));
			UTEST_FALSE("No reset in the block it goes absent", Gate.ConsumeResume());

			// Once absent it stays absent, whatever the stale state test says.
			UTEST_TRUE("Stays absent", Gate.ShouldGoAbsent(true, false));
			UTEST_FALSE("Still no reset while absent", Gate.ConsumeResume());

			// The first block with input resets once, then processes normally.
			UTEST_FALSE("Input returning processes", Gate.ShouldGoAbsent(false, false));
			UTEST_TRUE("The return asks for a reset", Gate.ConsumeResume());
			UTEST_FALSE("Only once", Gate.ConsumeResume());
			UTEST_FALSE("A present block after the return doesn't reset again", Gate.ShouldGoAbsent(false, false) || Gate.ConsumeResume());

			// Input returning before the gate fired was never absent, so there's nothing to reset.
			Gate.Reset();
			if (RequiredQuietBlocks > 1)
			{
				UTEST_FALSE("Counting", Gate.ShouldGoAbsent(true, true));
			}
			UTEST_FALSE("Input back before the cutoff", Gate.ShouldGoAbsent(false, true));
			UTEST_FALSE("No reset without having gone absent", Gate.ConsumeResume());
		}

		// Zero quiet blocks would go absent with no evidence at all, so it means one.
		FTailGate Clamped(0);
		UTEST_FALSE("Counting from a clamped gate", Clamped.ShouldGoAbsent(true, false));
		UTEST_TRUE("Absent after one quiet block", Clamped.ShouldGoAbsent(true, true));

		// A node that misses the resume on the first block back still gets it on the next.
		UTEST_FALSE("Input back", Clamped.ShouldGoAbsent(false, false));
		UTEST_FALSE("Still present", Clamped.ShouldGoAbsent(false, false));
		UTEST_TRUE("The resume is kept until consumed", Clamped.ConsumeResume());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsenceTailDrainTest,
		"Audio.Metasound.AbsenceTail.Drain",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsenceTailDrainTest::RunTest(const FString&)
	{
		constexpr int32 BlockFrames = 256;
		constexpr int32 LongestRead = 1024;

		FDrainTracker Tracker;
		UTEST_TRUE("Never written is drained", Tracker.HasDrained(LongestRead));

		Tracker.NoteWrite(true, BlockFrames);
		UTEST_FALSE("A loud write fills the line", Tracker.HasDrained(LongestRead));

		// Exactly a 1024-frame read after the loud block: three quiet blocks (768) aren't enough, the fourth lands on it.
		for (int32 Block = 0; Block < 3; ++Block)
		{
			Tracker.NoteWrite(false, BlockFrames);
		}
		UTEST_FALSE("768 frames short of a 1024-frame read", Tracker.HasDrained(LongestRead));
		Tracker.NoteWrite(false, BlockFrames);
		UTEST_TRUE("Drained when the read head reaches the last loud write", Tracker.HasDrained(LongestRead));

		// The answer depends on the reach asked about, which is why a node passes its longest, not its current.
		UTEST_TRUE("1024 frames on, a 1000-frame reach has drained", Tracker.HasDrained(1000));
		UTEST_FALSE("A 2000-frame reach has not", Tracker.HasDrained(2000));

		Tracker.NoteWrite(true, BlockFrames);
		UTEST_FALSE("A new loud write re-arms it", Tracker.HasDrained(LongestRead));

		Tracker.Reset();
		UTEST_TRUE("Reset forgets the line", Tracker.HasDrained(LongestRead));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsenceTailThresholdTest,
		"Audio.Metasound.AbsenceTail.Threshold",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsenceTailThresholdTest::RunTest(const FString&)
	{
		// Pinned rather than assumed, so a value left by an ini or an earlier test can't move the boundary.
		const FScopedCVar<float> Pinned(TEXT("au.MetaSound.AbsenceTail.Threshold"), 1.0e-6f, "FAbsenceTailThresholdTest");
		UTEST_TRUE("Pinned at -120 dBFS", GetThreshold() == 1.0e-6f);

		TArray<float> Block;
		Block.Init(0.f, 256);
		UTEST_TRUE("Silence is below", IsBelowThreshold(Block));
		UTEST_TRUE("An empty view is below", IsBelowThreshold(TArrayView<const float>()));

		Block[17] = -2.0e-6f;
		UTEST_FALSE("A single sample over -120 dBFS, negative, is not", IsBelowThreshold(Block));
		Block[17] = 1.0e-6f;
		UTEST_FALSE("Exactly -120 dBFS is not below it", IsBelowThreshold(Block));
		Block[17] = 5.0e-7f;
		UTEST_TRUE("Under -120 dBFS is", IsBelowThreshold(Block));

		Block[3] = std::numeric_limits<float>::quiet_NaN();
		UTEST_FALSE("A NaN is never quiet", IsBelowThreshold(Block));
		Block[3] = 0.f;

		{
			const FScopedCVar<float> Override(TEXT("au.MetaSound.AbsenceTail.Threshold"), 1.0e-7f, "FAbsenceTailThresholdTest");
			UTEST_TRUE("The cvar overrides the threshold", GetThreshold() == 1.0e-7f);
			UTEST_FALSE("And the test follows it", IsBelowThreshold(Block));
		}
		UTEST_TRUE("Back to the pinned value after the override", GetThreshold() == 1.0e-6f);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAbsenceTailQuietBlocksTest,
		"Audio.Metasound.AbsenceTail.QuietBlocks",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAbsenceTailQuietBlocksTest::RunTest(const FString&)
	{
		// 10 ms at 48 kHz is 480 frames.
		UTEST_EQUAL("256 frames keeps the two-block floor", GetQuietBlocks(FOperatorSettings(48000, 48000.f / 256.f), MinBiquadQuietSeconds), 2);
		UTEST_EQUAL("64 frames rounds 7.5 up", GetQuietBlocks(FOperatorSettings(48000, 48000.f / 64.f), MinBiquadQuietSeconds), 8);
		UTEST_EQUAL("32 frames", GetQuietBlocks(FOperatorSettings(48000, 48000.f / 32.f), MinBiquadQuietSeconds), 15);
		UTEST_EQUAL("No time still means two", GetQuietBlocks(FOperatorSettings(48000, 48000.f / 32.f), 0.f), 2);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
