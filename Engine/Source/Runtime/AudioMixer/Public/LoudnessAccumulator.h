// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"

#define UE_API AUDIOMIXER_API

namespace Audio
{
	namespace BS1770
	{
		/** Measurements below this loudness are excluded from gated loudness and loudness range. */
		inline constexpr float AbsoluteGateLufs = -70.f;

		/** Loudness reported for a zero mean square, so results stay finite. */
		inline constexpr float MinLufs = -144.f;

		UE_API float MeanSquareToLufs(double InWeightedMeanSquare);
		UE_API double LufsToMeanSquare(float InLufs);
	}

	/** Derives momentary (400ms) and short-term (3s) loudness from the K-weighted mean squares of consecutive 100ms blocks, such as FLKFSAnalyzer results with a 100ms AnalysisPeriod and AnalysisWindowDuration. */
	class FLoudnessSlidingWindow
	{
	public:
		static constexpr int32 NumMomentaryBlocks = 4;
		static constexpr int32 NumShortTermBlocks = 30;

		UE_API void Reset();
		UE_API void AddBlock(double InWeightedMeanSquare);

		UE_API double GetMomentaryMeanSquare() const;
		UE_API double GetShortTermMeanSquare() const;

		bool IsMomentaryValid() const { return NumBlocks >= NumMomentaryBlocks; }
		bool IsShortTermValid() const { return NumBlocks >= NumShortTermBlocks; }

	private:
		double GetMeanOfMostRecent(int32 InNumBlocks) const;

		double History[NumShortTermBlocks] = {};
		int32 WriteIndex = 0;
		int32 NumBlocks = 0;
	};

	/** FLoudnessHistogram
	 *
	 * Bookkeeping for the loudness monitor, not a meter: it accumulates loudness measurements that FLKFSAnalyzer produced.
	 * Counts loudness measurements over an unbounded duration in 0.1 LU bins held inline (no allocation), so loudness range
	 * (EBU Tech 3342) can be computed at any time from short-term measurements. A bin reports its centre (within 0.05 LU);
	 * the open-ended top bin reports the mean of its measurements.
	 */
	class FLoudnessHistogram
	{
	public:
		static constexpr float BinWidthLu = 0.1f;
		// Unclamped input can measure well above full scale; the top bin also holds anything louder.
		static constexpr float MaxLufs = 30.f;
		static constexpr int32 NumBins = 1000;
		static_assert(NumBins * BinWidthLu >= MaxLufs - BS1770::AbsoluteGateLufs - UE_KINDA_SMALL_NUMBER);

		UE_API void Reset();

		/** Add one measurement. Measurements below the absolute gate, and non-finite ones, are ignored. Returns the bin, or INDEX_NONE if ignored. */
		UE_API int32 Add(double InWeightedMeanSquare);

		/** Number of measurements above the absolute gate. */
		int64 GetNumMeasurements() const { return NumMeasurements; }

		/** Loudness range (95th minus 10th percentile above a -20 LU relative gate). */
		UE_API TOptional<float> ComputeLoudnessRange() const;

	protected:
		uint32 BinCounts[NumBins] = {};
		int64 NumMeasurements = 0;
		double TotalMeanSquare = 0.0;

	private:
		float ComputeRelativeGateLufs(float InRelativeGateLu) const;
		static float GetBinLowerLufs(int32 InBinIndex);
		float GetBinLoudness(int32 InBinIndex) const;

		double TopBinMeanSquareSum = 0.0;
	};

	/** FGatedLoudnessHistogram
	 *
	 * Also sums each bin's mean squares, so integrated loudness with the -10 LU relative gate (ITU-R BS.1770-5) can be computed
	 * from momentary measurements. Each bin's mean is exact; only the bin the relative gate falls in is approximated, by
	 * including it when its mean is above the gate.
	 */
	class FGatedLoudnessHistogram : public FLoudnessHistogram
	{
	public:
		UE_API void Reset();

		/** Add one measurement. Measurements below the absolute gate, and non-finite ones, are ignored. */
		UE_API void Add(double InWeightedMeanSquare);

		/** Integrated loudness with the -10 LU relative gate. Unset until a measurement passes the absolute gate. */
		UE_API TOptional<float> ComputeGatedLoudness() const;

	private:
		double BinMeanSquareSums[NumBins] = {};
	};
}

#undef UE_API
