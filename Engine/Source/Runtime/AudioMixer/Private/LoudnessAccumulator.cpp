// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessAccumulator.h"

#include "HAL/UnrealMemory.h"

namespace Audio
{
	namespace BS1770Private
	{
		constexpr double LoudnessOffsetLu = -0.691;
	}

	namespace BS1770
	{
		float MeanSquareToLufs(double InWeightedMeanSquare)
		{
			if (InWeightedMeanSquare <= 0.0)
			{
				return MinLufs;
			}
			return FMath::Max(MinLufs, static_cast<float>(BS1770Private::LoudnessOffsetLu + 10.0 * FMath::LogX(10.0, InWeightedMeanSquare)));
		}

		double LufsToMeanSquare(float InLufs)
		{
			return FMath::Pow(10.0, (static_cast<double>(InLufs) - BS1770Private::LoudnessOffsetLu) / 10.0);
		}
	}

	void FLoudnessSlidingWindow::Reset()
	{
		*this = FLoudnessSlidingWindow();
	}

	void FLoudnessSlidingWindow::AddBlock(double InWeightedMeanSquare)
	{
		History[WriteIndex] = InWeightedMeanSquare;
		WriteIndex = (WriteIndex + 1) % NumShortTermBlocks;
		NumBlocks = FMath::Min(NumBlocks + 1, NumShortTermBlocks);
	}

	double FLoudnessSlidingWindow::GetMomentaryMeanSquare() const
	{
		return GetMeanOfMostRecent(NumMomentaryBlocks);
	}

	double FLoudnessSlidingWindow::GetShortTermMeanSquare() const
	{
		return GetMeanOfMostRecent(NumShortTermBlocks);
	}

	double FLoudnessSlidingWindow::GetMeanOfMostRecent(int32 InNumBlocks) const
	{
		const int32 NumToAverage = FMath::Min(InNumBlocks, NumBlocks);
		if (NumToAverage == 0)
		{
			return 0.0;
		}

		double Sum = 0.0;
		for (int32 Offset = 1; Offset <= NumToAverage; ++Offset)
		{
			Sum += History[(WriteIndex - Offset + NumShortTermBlocks) % NumShortTermBlocks];
		}
		return Sum / NumToAverage;
	}

	void FLoudnessHistogram::Reset()
	{
		FMemory::Memzero(BinCounts);
		NumMeasurements = 0;
		TotalMeanSquare = 0.0;
		TopBinMeanSquareSum = 0.0;
	}

	int32 FLoudnessHistogram::Add(double InWeightedMeanSquare)
	{
		static const double AbsoluteGateMeanSquare = BS1770::LufsToMeanSquare(BS1770::AbsoluteGateLufs);
		if (!FMath::IsFinite(InWeightedMeanSquare) || InWeightedMeanSquare <= AbsoluteGateMeanSquare)
		{
			return INDEX_NONE;
		}

		const float Lufs = BS1770::MeanSquareToLufs(InWeightedMeanSquare);
		const int32 BinIndex = FMath::Clamp(FMath::FloorToInt32((Lufs - BS1770::AbsoluteGateLufs) / BinWidthLu), 0, NumBins - 1);
		++BinCounts[BinIndex];
		if (BinIndex == NumBins - 1)
		{
			TopBinMeanSquareSum += InWeightedMeanSquare;
		}
		++NumMeasurements;
		TotalMeanSquare += InWeightedMeanSquare;
		return BinIndex;
	}

	float FLoudnessHistogram::ComputeRelativeGateLufs(float InRelativeGateLu) const
	{
		return BS1770::MeanSquareToLufs(TotalMeanSquare / NumMeasurements) + InRelativeGateLu;
	}

	float FLoudnessHistogram::GetBinLowerLufs(int32 InBinIndex)
	{
		return BS1770::AbsoluteGateLufs + InBinIndex * BinWidthLu;
	}

	float FLoudnessHistogram::GetBinLoudness(int32 InBinIndex) const
	{
		if (InBinIndex == NumBins - 1)
		{
			return BS1770::MeanSquareToLufs(TopBinMeanSquareSum / BinCounts[InBinIndex]);
		}
		return GetBinLowerLufs(InBinIndex) + 0.5f * BinWidthLu;
	}

	TOptional<float> FLoudnessHistogram::ComputeLoudnessRange() const
	{
		if (NumMeasurements == 0)
		{
			return {};
		}

		// The bin the gate falls in is counted by the share of the bin above it.
		const float RelativeGateLufs = ComputeRelativeGateLufs(-20.f);
		const auto GetGatedBinCount = [this, RelativeGateLufs](int32 InBinIndex)
		{
			const double FractionAboveGate = FMath::Clamp((GetBinLowerLufs(InBinIndex) + BinWidthLu - RelativeGateLufs) / BinWidthLu, 0.f, 1.f);
			return FractionAboveGate * BinCounts[InBinIndex];
		};

		double GatedCount = 0.0;
		for (int32 BinIndex = 0; BinIndex < NumBins; ++BinIndex)
		{
			GatedCount += GetGatedBinCount(BinIndex);
		}
		if (GatedCount <= 0.0)
		{
			return {};
		}

		// Nearest rank, matching libebur128.
		const double LowRank = FMath::RoundToDouble(0.10 * (GatedCount - 1.0));
		const double HighRank = FMath::RoundToDouble(0.95 * (GatedCount - 1.0));
		TOptional<float> LowLufs;
		TOptional<float> HighLufs;
		double CumulativeCount = 0.0;
		for (int32 BinIndex = 0; BinIndex < NumBins && !HighLufs.IsSet(); ++BinIndex)
		{
			const double GatedBinCount = GetGatedBinCount(BinIndex);
			if (GatedBinCount <= 0.0)
			{
				continue;
			}
			CumulativeCount += GatedBinCount;
			if (!LowLufs.IsSet() && CumulativeCount > LowRank)
			{
				LowLufs = GetBinLoudness(BinIndex);
			}
			if (CumulativeCount > HighRank)
			{
				HighLufs = GetBinLoudness(BinIndex);
			}
		}

		return HighLufs.GetValue() - LowLufs.GetValue();
	}

	void FGatedLoudnessHistogram::Reset()
	{
		FLoudnessHistogram::Reset();
		FMemory::Memzero(BinMeanSquareSums);
	}

	void FGatedLoudnessHistogram::Add(double InWeightedMeanSquare)
	{
		const int32 BinIndex = FLoudnessHistogram::Add(InWeightedMeanSquare);
		if (BinIndex != INDEX_NONE)
		{
			BinMeanSquareSums[BinIndex] += InWeightedMeanSquare;
		}
	}

	TOptional<float> FGatedLoudnessHistogram::ComputeGatedLoudness() const
	{
		if (NumMeasurements == 0)
		{
			return {};
		}

		const double RelativeGateMeanSquare = TotalMeanSquare / NumMeasurements * 0.1;
		double GatedSum = 0.0;
		uint64 GatedCount = 0;
		for (int32 BinIndex = 0; BinIndex < NumBins; ++BinIndex)
		{
			if (BinCounts[BinIndex] > 0 && BinMeanSquareSums[BinIndex] > RelativeGateMeanSquare * BinCounts[BinIndex])
			{
				GatedSum += BinMeanSquareSums[BinIndex];
				GatedCount += BinCounts[BinIndex];
			}
		}

		if (GatedCount == 0)
		{
			return {};
		}
		return BS1770::MeanSquareToLufs(GatedSum / GatedCount);
	}
}
