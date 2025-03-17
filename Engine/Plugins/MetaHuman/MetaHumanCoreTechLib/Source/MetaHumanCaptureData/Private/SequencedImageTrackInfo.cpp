// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencedImageTrackInfo.h"

namespace UE::MetaHuman
{

FSequencedImageTrackInfo::FSequencedImageTrackInfo(FFrameRate InSourceFrameRate, TRange<FFrameNumber> InSequenceFrameRange) :
	SourceFrameRate(MoveTemp(InSourceFrameRate)),
	SequenceFrameRange(MoveTemp(InSequenceFrameRange))
{
}

FSequencedImageTrackInfo::~FSequencedImageTrackInfo() = default;

FFrameRate FSequencedImageTrackInfo::GetSourceFrameRate() const
{
	return SourceFrameRate;
}

TRange<FFrameNumber> FSequencedImageTrackInfo::GetSequenceFrameRange() const
{
	return SequenceFrameRange;
}

bool FrameRatesAreCompatible(const FFrameRate InFirstFrameRate, const FFrameRate InSecondFrameRate)
{
	if (InFirstFrameRate == InSecondFrameRate)
	{
		return true;
	}

	const double FirstFrameRate = InFirstFrameRate.AsDecimal();
	const double SecondFrameRate = InSecondFrameRate.AsDecimal();
	const double MaxFrameRate = FMath::Max(FirstFrameRate, SecondFrameRate);
	const double MinFrameRate = FMath::Min(FirstFrameRate, SecondFrameRate);

	if (MinFrameRate <= UE_SMALL_NUMBER)
	{
		// One of the frame rates is zero, one is not - incompatible
		return false;
	}

	const double Remainder = FMath::Fmod(MaxFrameRate, MinFrameRate);
	const bool bRemainderIsNearlyZero = FMath::IsNearlyZero(Remainder);

	return bRemainderIsNearlyZero;
}

bool TracksHaveCompatibleFrameRates(const TArray<FSequencedImageTrackInfo>& InSequencedImageTrackInfos)
{
	if (InSequencedImageTrackInfos.Num() < 2)
	{
		return true;
	}

	for (int32 FirstIndex = 0; FirstIndex < InSequencedImageTrackInfos.Num(); ++FirstIndex)
	{
		const FFrameRate FirstFrameRate = InSequencedImageTrackInfos[FirstIndex].GetSourceFrameRate();

		for (int32 SecondIndex = FirstIndex + 1; SecondIndex < InSequencedImageTrackInfos.Num(); ++SecondIndex)
		{
			const FFrameRate SecondFrameRate = InSequencedImageTrackInfos[SecondIndex].GetSourceFrameRate();

			if (!FrameRatesAreCompatible(FirstFrameRate, SecondFrameRate))
			{
				return false;
			}
		}
	}

	return true;
}

bool TracksHaveDifferentFrameRates(const TArray<UE::MetaHuman::FSequencedImageTrackInfo>& InSequencedImageTrackInfos)
{
	if (InSequencedImageTrackInfos.Num() < 2)
	{
		return false;
	}

	for (int32 FirstIndex = 0; FirstIndex < InSequencedImageTrackInfos.Num(); ++FirstIndex)
	{
		const FFrameRate FirstFrameRate = InSequencedImageTrackInfos[FirstIndex].GetSourceFrameRate();

		for (int32 SecondIndex = FirstIndex + 1; SecondIndex < InSequencedImageTrackInfos.Num(); ++SecondIndex)
		{
			const FFrameRate SecondFrameRate = InSequencedImageTrackInfos[SecondIndex].GetSourceFrameRate();

			if (SecondFrameRate != FirstFrameRate)
			{
				return true;
			}
		}
	}

	return false;
}

int32 FindFirstCommonFrameNumber(TArray<UE::MetaHuman::FSequencedImageTrackInfo> InSequencedImageTrackInfos)
{
	int32 FirstFrameInAllTracks = -1;

	if (InSequencedImageTrackInfos.IsEmpty())
	{
		return FirstFrameInAllTracks;
	}

	int32 HighestLowerBound = -1;
	int32 HighestUpperBound = -1;

	for (const FSequencedImageTrackInfo& SequencedImageTrackInfo : InSequencedImageTrackInfos)
	{
		HighestLowerBound = FMath::Max(HighestLowerBound, SequencedImageTrackInfo.GetSequenceFrameRange().GetLowerBoundValue().Value);
		HighestUpperBound = FMath::Max(HighestUpperBound, SequencedImageTrackInfo.GetSequenceFrameRange().GetUpperBoundValue().Value);
	}

	// Anything below the highest lower bound frame number will not exist in all tracks (by definition) so we can start our search here
	int32 FrameNumber = HighestLowerBound;

	while (FrameNumber <= HighestUpperBound)
	{
		int32 NumTracksWithThisFrameNumber = 0;

		for (const FSequencedImageTrackInfo& SequencedImageTrackInfo : InSequencedImageTrackInfos)
		{
			const int32 FrameNumberLow = SequencedImageTrackInfo.GetSequenceFrameRange().GetLowerBoundValue().Value;
			const int32 FrameNumberHigh = SequencedImageTrackInfo.GetSequenceFrameRange().GetUpperBoundValue().Value;

			if (FrameNumber >= FrameNumberLow && FrameNumber <= FrameNumberHigh)
			{
				++NumTracksWithThisFrameNumber;
			}
		}

		if (NumTracksWithThisFrameNumber == InSequencedImageTrackInfos.Num())
		{
			FirstFrameInAllTracks = FrameNumber;
			break;
		}

		++FrameNumber;
	}

	return FirstFrameInAllTracks;
}

TArray<FFrameNumber> CalculateRateMatchingDropFrames(
	FFrameRate InTargetFrameRate,
	TArray<UE::MetaHuman::FSequencedImageTrackInfo> InSequencedImageTrackInfos
)
{
	TArray<FFrameNumber> DropFrames;

	if (InSequencedImageTrackInfos.IsEmpty())
	{
		return DropFrames;
	}

	int32 MinFrameNumber = std::numeric_limits<int32>::max();
	int32 MaxFrameNumber = -1;
	int32 MaxFrameRateRatio = -1;

	for (const FSequencedImageTrackInfo& SequencedImageTrackInfo : InSequencedImageTrackInfos)
	{
		MinFrameNumber = FMath::Min(MinFrameNumber, SequencedImageTrackInfo.GetSequenceFrameRange().GetLowerBoundValue().Value);
		MaxFrameNumber = FMath::Max(MaxFrameNumber, SequencedImageTrackInfo.GetSequenceFrameRange().GetUpperBoundValue().Value);
		MaxFrameRateRatio = FMath::Max(MaxFrameRateRatio, FMath::Abs(InTargetFrameRate.AsDecimal() / SequencedImageTrackInfo.GetSourceFrameRate().AsDecimal()));
	}

	const int32 FirstCommonFrameNumber = FindFirstCommonFrameNumber(InSequencedImageTrackInfos);

	if (FirstCommonFrameNumber > MinFrameNumber)
	{
		// The tracks are not already aligned, so we mark all frames leading up to the first common frame as dropped
		for (int32 FrameNumber = MinFrameNumber; FrameNumber < FirstCommonFrameNumber; ++FrameNumber)
		{
			DropFrames.Emplace(FrameNumber);
		}
	}

	if (MaxFrameRateRatio > 1)
	{
		int32 FrameNumber = FirstCommonFrameNumber + 1;
		const int32 NumFramesToSkip = MaxFrameRateRatio - 1;
		int32 NumSkipsRemaining = NumFramesToSkip;

		while (FrameNumber <= MaxFrameNumber)
		{
			if (NumSkipsRemaining > 0)
			{
				DropFrames.Emplace(FrameNumber);
				--NumSkipsRemaining;
			}
			else
			{
				NumSkipsRemaining = NumFramesToSkip;
			}

			++FrameNumber;
		}
	}

	return DropFrames;
}

TArray<FFrameNumber> CalculateRateMatchingDropFrames(
	FFrameRate InTargetFrameRate,
	TArray<UE::MetaHuman::FSequencedImageTrackInfo> InSequencedImageTrackInfos,
	const TRange<FFrameNumber>& InRangeLimit
)
{
	TArray<FFrameNumber> DropFrames = CalculateRateMatchingDropFrames(InTargetFrameRate, MoveTemp(InSequencedImageTrackInfos));
	TArray<FFrameNumber> DropFramesInRange;

	for (const FFrameNumber FrameNumber : DropFrames)
	{
		if (FrameNumber >= InRangeLimit.GetLowerBoundValue() && FrameNumber <= InRangeLimit.GetUpperBoundValue())
		{
			DropFramesInRange.Emplace(FrameNumber);
		}
	}

	return DropFramesInRange;
}



}
