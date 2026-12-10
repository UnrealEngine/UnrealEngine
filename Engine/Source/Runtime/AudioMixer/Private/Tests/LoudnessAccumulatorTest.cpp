// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessAccumulator.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Audio
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FLoudnessHistogramGatingTest,
		"Audio.LoudnessMonitor.Accumulator.HistogramGating",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FLoudnessHistogramGatingTest::RunTest(const FString&)
	{
		{
			// Pre-clamp audio can measure above full scale, even beyond the histogram's range.
			FGatedLoudnessHistogram Histogram;
			for (int32 Index = 0; Index < 10; ++Index)
			{
				Histogram.Add(BS1770::LufsToMeanSquare(20.f));
				Histogram.Add(BS1770::LufsToMeanSquare(40.f));
			}
			TestNearlyEqual(TEXT("Measurements beyond the histogram range keep their loudness"), Histogram.ComputeGatedLoudness().Get(BS1770::MinLufs), 40.f, 0.1f);
			TestNearlyEqual(TEXT("Loudness range reaches beyond the histogram range"), Histogram.ComputeLoudnessRange().Get(0.f), 20.f, 0.2f);
		}

		{
			FGatedLoudnessHistogram AboveGate;
			FGatedLoudnessHistogram BelowGate;
			for (int32 Index = 0; Index < 10; ++Index)
			{
				AboveGate.Add(BS1770::LufsToMeanSquare(-69.f));
				BelowGate.Add(BS1770::LufsToMeanSquare(-71.f));
			}
			TestNearlyEqual(TEXT("Just above the -70 LUFS absolute gate"), AboveGate.ComputeGatedLoudness().Get(BS1770::MinLufs), -69.f, 0.1f);
			TestFalse(TEXT("Just below the -70 LUFS absolute gate"), BelowGate.ComputeGatedLoudness().IsSet());
		}

		{
			// A cluster just above a relative gate that falls inside its 0.1 LU bin must still pass.
			FGatedLoudnessHistogram Histogram;
			for (int32 Index = 0; Index < 90; ++Index)
			{
				Histogram.Add(BS1770::LufsToMeanSquare(-30.01f));
			}
			for (int32 Index = 0; Index < 10; ++Index)
			{
				Histogram.Add(BS1770::LufsToMeanSquare(-10.46f));
			}
			TestNearlyEqual(TEXT("Gate inside a bin"), Histogram.ComputeGatedLoudness().Get(BS1770::MinLufs), -20.05f, 0.1f);
		}

		{
			FGatedLoudnessHistogram Histogram;
			for (int32 Index = 0; Index < 10; ++Index)
			{
				Histogram.Add(BS1770::LufsToMeanSquare(-80.f));
			}
			TestFalse(TEXT("Silence has no gated loudness"), Histogram.ComputeGatedLoudness().IsSet());
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FLoudnessSlidingWindowTest,
		"Audio.LoudnessMonitor.Accumulator.Sliding",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FLoudnessSlidingWindowTest::RunTest(const FString&)
	{
		FLoudnessSlidingWindow Sliding;
		for (int32 Index = 0; Index < FLoudnessSlidingWindow::NumShortTermBlocks - 1; ++Index)
		{
			Sliding.AddBlock(BS1770::LufsToMeanSquare(-40.f));
		}
		TestFalse(TEXT("Short-term needs 3s of blocks"), Sliding.IsShortTermValid());
		for (int32 Index = 0; Index < FLoudnessSlidingWindow::NumMomentaryBlocks; ++Index)
		{
			Sliding.AddBlock(BS1770::LufsToMeanSquare(-20.f));
		}
		TestNearlyEqual(TEXT("Momentary covers the last 400ms"), BS1770::MeanSquareToLufs(Sliding.GetMomentaryMeanSquare()), -20.f, 0.01f);
		TestTrue(TEXT("Short-term becomes valid once 3s of blocks arrive"), Sliding.IsShortTermValid());
		TestNearlyEqual(TEXT("Short-term mixes in the quieter blocks"), BS1770::MeanSquareToLufs(Sliding.GetShortTermMeanSquare()), -28.48f, 0.1f);
		Sliding.Reset();
		TestFalse(TEXT("Reset empties the window"), Sliding.IsMomentaryValid());
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
