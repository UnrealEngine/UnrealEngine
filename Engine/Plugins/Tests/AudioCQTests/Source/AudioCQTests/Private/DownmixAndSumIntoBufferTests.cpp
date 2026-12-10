// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "CQTest.h"
#include "DSP/BufferVectorOperations.h"
#include "Tests/EnsureScope.h"

// DownmixAndSumIntoBuffer() indexes Gains as NumSourceChannels * NumDestinationChannels, but the gain
// matrix is sized by the caller, so an out-of-range channel count read past it. The TArrayView overload
// additionally divided by NumSourceChannels. Both channel counts are now validated up front, so an
// invalid count returns without touching the destination buffer.

namespace DownmixSumTest
{
	static constexpr int32 NumFrames = 64;
	static constexpr int32 MaxSupportedChannels = 8;

	struct FChannelCounts
	{
		int32 NumSourceChannels = 0;
		int32 NumDestinationChannels = 0;
	};


	// Distinct non-zero samples so any write into the destination buffer is detectable.
	static TArray<float> MakeRamp(int32 NumSamples)
	{
		TArray<float> Buffer;
		Buffer.Reserve(NumSamples);
		for (int32 Index = 0; Index < NumSamples; ++Index)
		{
			Buffer.Add(static_cast<float>(Index + 1));
		}
		return Buffer;
	}

	static TArray<float> MakeGains(int32 NumSourceChannels, int32 NumDestinationChannels, float GainValue)
	{
		TArray<float> Gains;
		Gains.Init(GainValue, NumSourceChannels * NumDestinationChannels);
		return Gains;
	}
} // namespace DownmixSumTest

TEST_CLASS(DownmixAndSumIntoBufferTests, "Audio.SignalProcessing.DownmixAndSumIntoBuffer")
{
	static constexpr int32 NumFrames = DownmixSumTest::NumFrames;
	static constexpr int32 MaxChannels = DownmixSumTest::MaxSupportedChannels;

	TEST_METHOD(ValidChannelCounts_SumsIntoExistingContents)
	{
		TestCommandBuilder.Do([this]()
		{
			const TArray<float> Source = DownmixSumTest::MakeRamp(2 * NumFrames);
			const TArray<float> Gains = DownmixSumTest::MakeGains(2, 2, 0.5f);

			TArray<float> Destination;
			Destination.Init(1.0f, 2 * NumFrames);

			Audio::DownmixAndSumIntoBuffer(2, 2, Source, Destination, Gains.GetData());

			for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
			{
				const float Expected = 1.0f + 0.5f * (Source[FrameIndex * 2] + Source[FrameIndex * 2 + 1]);
				ASSERT_THAT(IsNear(Expected, Destination[FrameIndex * 2], 1e-3f));
				ASSERT_THAT(IsNear(Expected, Destination[FrameIndex * 2 + 1], 1e-3f));
			}
		});
	}

	// 8x8 is the largest matrix the downmix supports and must not be rejected by the validation.
	TEST_METHOD(MaxSupportedChannelCounts_AreNotRejected)
	{
		TestCommandBuilder.Do([this]()
		{
			const TArray<float> Source = DownmixSumTest::MakeRamp(MaxChannels * NumFrames);
			const TArray<float> Gains = DownmixSumTest::MakeGains(MaxChannels, MaxChannels, 1.0f);

			TArray<float> Destination;
			Destination.Init(0.0f, MaxChannels * NumFrames);

			Audio::DownmixAndSumIntoBuffer(MaxChannels, MaxChannels, Source, Destination, Gains.GetData());

			// With unity gains every destination channel sums all source channels of its frame.
			for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
			{
				float Expected = 0.0f;
				for (int32 ChannelIndex = 0; ChannelIndex < MaxChannels; ++ChannelIndex)
				{
					Expected += Source[FrameIndex * MaxChannels + ChannelIndex];
				}

				for (int32 ChannelIndex = 0; ChannelIndex < MaxChannels; ++ChannelIndex)
				{
					ASSERT_THAT(IsNear(Expected, Destination[FrameIndex * MaxChannels + ChannelIndex], 1e-2f));
				}
			}
		});
	}

	// The TArrayView overload divides SourceBuffer.Num() by NumSourceChannels to derive the frame count.
	TEST_METHOD(NonPositiveSourceChannels_DoesNotDivideByZero)
	{
		TestCommandBuilder.Do([this]()
		{
			const TArray<float> Source = DownmixSumTest::MakeRamp(2 * NumFrames);
			const TArray<float> Gains = DownmixSumTest::MakeGains(2, 2, 0.5f);

			TArray<float> Destination;
			Destination.Init(1.0f, 2 * NumFrames);
			const TArray<float> Baseline = Destination;

			for (const int32 NumSourceChannels : { 0, -1 })
			{
				// Re-arm before each case, then absorb the ensure so it never reaches the log.
				ResetEnsureState();
				FEnsureScope EnsureScope;

				Audio::DownmixAndSumIntoBuffer(NumSourceChannels, 2, Source, Destination, Gains.GetData());

				ASSERT_THAT(AreEqual(Baseline, Destination));
#if DO_ENSURE
				// Check that an ensure actually fired
				ASSERT_THAT(IsTrue(EnsureScope.GetCount() > 0, TEXT("Channel count validation did not trip")));
#endif
			}
		});
	}

	// Gains is sized for the valid 2x2 case, so every invalid pair below would index past it.
	TEST_METHOD(OutOfRangeChannelCounts_LeaveDestinationUnmodified)
	{
		TestCommandBuilder.Do([this]()
		{
			const TArray<float> Source = DownmixSumTest::MakeRamp(2 * NumFrames);
			const TArray<float> Gains = DownmixSumTest::MakeGains(2, 2, 0.5f);

			TArray<float> Destination;
			Destination.Init(1.0f, 2 * NumFrames);
			const TArray<float> Baseline = Destination;

			const TArray<DownmixSumTest::FChannelCounts> InvalidChannelCounts = {
				{ 0, 2 }, { -1, 2 }, { MaxChannels + 1, 2 }, { 16, 2 },
				{ 2, 0 }, { 2, -1 }, { 2, MaxChannels + 1 }, { 2, 16 },
			};

			for (const DownmixSumTest::FChannelCounts& ChannelCounts : InvalidChannelCounts)
			{
				const FString Context = FString::Printf(TEXT("%d source channels, %d destination channels"),
					ChannelCounts.NumSourceChannels, ChannelCounts.NumDestinationChannels);

				// Re-arm before each case, then absorb the ensures so they never reach the log.
				ResetEnsureState();
				FEnsureScope EnsureScope;

				Audio::DownmixAndSumIntoBuffer(ChannelCounts.NumSourceChannels, ChannelCounts.NumDestinationChannels,
					Source, Destination, Gains.GetData());
				ASSERT_THAT(AreEqual(Baseline, Destination, Context));

				Audio::DownmixAndSumIntoBuffer(ChannelCounts.NumSourceChannels, ChannelCounts.NumDestinationChannels,
					Source.GetData(), Destination.GetData(), NumFrames, Gains.GetData());
				ASSERT_THAT(AreEqual(Baseline, Destination, Context));

#if DO_ENSURE
				// One per overload: each validates independently.
				ASSERT_THAT(AreEqual(2, EnsureScope.GetCount(), Context));
#endif
			}
		});
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
