// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Misc/FrameRate.h"

namespace UE::TmvMedia::TimeUtils
{
	/**
	 * Compute the frame rate (num, den) for the given frame rate decimal value, which may have lost precision (a float,
	 * or the inverse of a duration in ticks): a whole rate, else a drop frame rate (N * 1000 / 1001), else a fraction
	 * with a small denominator (e.g. 25/2), else a drop frame rate above it.
	 */
	inline FFrameRate GetFrameRate(const double InFrameRate)
	{
		constexpr double RelativeTolerance = 1e-4;
		const auto IsNear = [InFrameRate, RelativeTolerance](double InCandidate)
		{
			return FMath::Abs(InCandidate - InFrameRate) <= RelativeTolerance * InFrameRate;
		};

		const double WholeRate = FMath::RoundToDouble(InFrameRate);
		if (IsNear(WholeRate))
		{
			return FFrameRate(static_cast<int32>(WholeRate), 1);
		}
		const double DropFrameNumerator = FMath::RoundToDouble(InFrameRate * 1.001) * 1000.0;
		if (IsNear(DropFrameNumerator / 1001.0))
		{
			return FFrameRate(static_cast<int32>(DropFrameNumerator), 1001);
		}
		constexpr int32 MaxDenominator = 100;
		for (int32 Denominator = 2; Denominator <= MaxDenominator; ++Denominator)
		{
			const double Numerator = FMath::RoundToDouble(InFrameRate * Denominator);
			if (IsNear(Numerator / Denominator))
			{
				return FFrameRate(static_cast<int32>(Numerator), Denominator);
			}
		}
		return FFrameRate(FMath::CeilToInt(InFrameRate) * 1000, 1001);
	}

	/**
	 * Compute the frame rate (num, den) for the given duration in seconds.
	 * 
	 * @param InDurationInSeconds Interval duration in seconds.
	 * @param InDefaultFrameRate Default frame rate returns in case duration is invalid.
	 * @return computed frame rate or default.
	 */
	inline FFrameRate ComputeFrameRateFromDuration(const double InDurationInSeconds, const FFrameRate& InDefaultFrameRate)
	{
		if (InDurationInSeconds > UE_DOUBLE_SMALL_NUMBER)
		{
			return GetFrameRate(1.0/InDurationInSeconds);
		}
		return InDefaultFrameRate;
	}
	
	/**
	 * Compute the frame rate (num, den) for the given interval duration.
	 * This function will consider the fractional frame rate as "drop frame".
	 * 
	 * @param InIntervalDuration interval duration
	 * @param InDefaultFrameRate Default frame rate returns in case duration is invalid.
	 * @return Computed frame rate or default.
	 */
	inline FFrameRate ComputeFrameRateFromDuration(const FTimespan& InIntervalDuration, const FFrameRate& InDefaultFrameRate)
	{
		return ComputeFrameRateFromDuration(InIntervalDuration.GetTotalSeconds(), InDefaultFrameRate);	
	}

	/**
	 * Returns the given media frame rate if valid, otherwise compute it from the given sample duration.
	 * @param InMediaFrameRate Media's frame rate determined by the player.
	 * @param InSampleDuration Current sample duration
	 * @return the resulting framerate, can be invalid.
	 */
	inline FFrameRate GetOrComputeFrameRate(const FFrameRate& InMediaFrameRate, const FTimespan& InSampleDuration)
	{
		if (InMediaFrameRate.IsValid())
		{
			return InMediaFrameRate;
		}
		return ComputeFrameRateFromDuration(InSampleDuration.GetTotalSeconds(), FFrameRate(0,0));
	}

	/**
	 * Snap a time-on-the-frame-grid (in seconds) to its nearest frame index at the given rate.
	 *
	 * FFrameRate::AsFrameNumber() floors, which under-counts by one when a sample time has lost
	 * sub-tick precision (e.g. 23.976 fps frames at N * 1001 / 24000 seconds can't be represented
	 * exactly in FTimespan's 100-ns ticks for most N). RoundToFrame on the FFrameTime split handles
	 * that case correctly.
	 */
	inline int32 RoundToFrameIndex(const FFrameRate& InFrameRate, double InSeconds)
	{
		return InFrameRate.AsFrameTime(InSeconds).RoundToFrame().Value;
	}
}
