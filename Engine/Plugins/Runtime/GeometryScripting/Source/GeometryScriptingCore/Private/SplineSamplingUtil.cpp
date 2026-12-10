// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SplineSamplingUtil.h"

#include "Components/SplineComponent.h"

namespace UE::Private::SplineSampling
{
	// Get the sampling range, and whether it is a distance range (otherwise, assume it's a time range)
	void GetRangeFromSamplingOptions(const USplineComponent* Spline, const FGeometryScriptSplineSamplingOptions& SamplingOptions, float& OutStart, float& OutEnd, bool& bOutIsDistanceRange)
	{
		OutStart = SamplingOptions.RangeStart;
		OutEnd = SamplingOptions.RangeEnd;
		bOutIsDistanceRange = 
			   SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::FullSpline
			|| SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::DistanceRange;
		if (bOutIsDistanceRange)
		{
			float SplineLength = Spline->GetSplineLength();
			
			if (SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::FullSpline)
			{
				OutStart = 0;
				OutEnd = SplineLength;
			}
		}
		// else it's a time range; values can be left as they are
	}

	// Note: this does *not* support wrapped values
	float DistanceToTime(const USplineComponent* Spline, float Distance, bool bConstantSpeed)
	{
		if (bConstantSpeed)
		{
			return Distance * Spline->Duration / FMath::Max(Spline->GetSplineLength(), UE_KINDA_SMALL_NUMBER);
		}
		else
		{
			checkSlow(Distance >= 0 && Distance <= Spline->GetSplineLength());
			return Spline->GetTimeAtDistanceAlongSpline(Distance);
		}
	};

	// Convert a Time parameter from a 'Constant Speed' to a 'Varying Speed' value, or vice versa
	// e.g., if bWasConstantSpeed is true, this reports what Time would get to the same location on the spline if we were instead evaluating the spline at varying speed
	float SwitchTimeType(const USplineComponent* Spline, float Time, bool bWasConstantSpeed, bool bAllowWrappingIfClosed)
	{
		const float Duration = FMath::Max(Spline->Duration, UE_KINDA_SMALL_NUMBER);
		float InRangeTime = Time;
		float TimeAtStartOfLoop = 0;
		if (!bAllowWrappingIfClosed)
		{
			InRangeTime = FMath::Clamp(Time, 0, Duration);
		}
		else
		{
			InRangeTime = FMath::Fmod(Time, Duration);
			if (InRangeTime < 0)
			{
				InRangeTime += Duration;
			}
			TimeAtStartOfLoop = FMath::Floor(Time / Duration) * Duration;
		}
		const float InRangeTimeFrac = InRangeTime / Duration;
		float InRangeDistance = 0;
		if (bWasConstantSpeed)
		{
			InRangeDistance = InRangeTimeFrac * Spline->GetSplineLength();
		}
		else
		{
			const int32 NumSegments = Spline->GetNumberOfSplineSegments();
			// Note: 'InputKey' values correspond to the spline in parameter space, in the range of 0 to NumSegments
			const float InRangeInputKey = InRangeTimeFrac * NumSegments;
			InRangeDistance = Spline->GetDistanceAlongSplineAtSplineInputKey(InRangeInputKey);
		}

		float ConvertedInRangeTime = DistanceToTime(Spline, InRangeDistance, !bWasConstantSpeed);
		return TimeAtStartOfLoop + ConvertedInRangeTime;
	}

	// Helper to handle UniformDistance or UniformTime sampling
	bool IterateSamplesInRange(
		const USplineComponent* Spline,
		const FGeometryScriptSplineSamplingOptions& SamplingOptions,
		bool bWantPos,
		TFunctionRef<void(const FVector&)> PositionFunc,
		bool bWantTime,
		TFunctionRef<void(float)> TimeFunc
	)
	{
		if (!bWantPos && !bWantTime)
		{
			return false;
		}

		float Start, End;
		bool bWasDistanceRange;
		GetRangeFromSamplingOptions(Spline, SamplingOptions, Start, End, bWasDistanceRange);
		// For consistent handling below, always convert Distance to a TimeRange_ConstantSpeed-based range (by re-scaling)
		if (bWasDistanceRange)
		{
			float DistanceToTimeFrac = Spline->Duration / FMath::Max(Spline->GetSplineLength(), UE_KINDA_SMALL_NUMBER);
			Start *= DistanceToTimeFrac;
			End *= DistanceToTimeFrac;
		}

		const bool bAllowWrap = Spline->IsClosedLoop() && SamplingOptions.RangeMethod != EGeometryScriptEvaluateSplineRange::FullSpline;

		// UniformDistance and UniformTime sampling correspond to two different parameterizations of the spline:
		// TimeRange_ConstantSpeed and TimeRange_VariableSpeed, respectively.
		// To make the sampling easier, we convert the range values to use the same parameterization as the sampling.
		bool bTimeRangeWasConstantSpeed = SamplingOptions.RangeMethod != EGeometryScriptEvaluateSplineRange::TimeRange_VariableSpeed;
		const bool bUniformSampleSpacing = SamplingOptions.SampleSpacing == EGeometryScriptSampleSpacing::UniformDistance;
		if (bUniformSampleSpacing != bTimeRangeWasConstantSpeed)
		{
			Start = SwitchTimeType(Spline, Start, bTimeRangeWasConstantSpeed, bAllowWrap);
			End = SwitchTimeType(Spline, End, bTimeRangeWasConstantSpeed, bAllowWrap);
		}
		
		const float MaxValue = FMath::Max(Spline->Duration, UE_KINDA_SMALL_NUMBER);
		if (!bAllowWrap)
		{
			End = FMath::Min(MaxValue, End);
			Start = FMath::Max(0, Start);
		}

		const float Range = End - Start;
		if (Range < 0)
		{
			return false;
		}

		auto GetPos = [bUniformSampleSpacing, Spline, &SamplingOptions](float Value) -> FVector
		{
			return Spline->GetLocationAtTime(Value, SamplingOptions.CoordinateSpace, bUniformSampleSpacing);
		};
		auto WrapValue = [MaxValue](float Value)
		{
			float WrappedValue = FMath::Fmod(Value, MaxValue);
			if (WrappedValue < 0)
			{
				WrappedValue += MaxValue;
			}
			return WrappedValue;
		};

		int32 UseSamples = FMath::Max(2, SamplingOptions.NumSamples);
		// If we span 0 range, just report the single point
		if (Range == 0)
		{
			UseSamples = 1;
		}
		// In non-loops, we adjust DivNum so we exactly sample the end of the spline
		// In loops we don't sample the endpoint, by convention, as it's the same as the start
		const bool bSampleExactEnd = !(Spline->IsClosedLoop() && SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::FullSpline);
		// Note this Max only applies for the Range==0 case where UseSamples is 1, make sure we don't divide by zero in that case.
		const float DivNum = FMath::Max(1.0f, float(UseSamples - (int32)bSampleExactEnd));

		for (int32 Idx = 0; Idx < UseSamples; Idx++)
		{
			float Value = Start + Range * ((float)Idx / DivNum);
			if (bAllowWrap)
			{
				Value = WrapValue(Value);
			}

			if (bWantPos)
			{
				FVector Pos = GetPos(Value);
				PositionFunc(Pos);
			}
			if (bWantTime)
			{
				TimeFunc(Value);
			}
		}
		return true;
	}

	// return true if it's a full loop, and we've omitted the final point (which matched the start point)
	bool ErrorBasedSampleInRange(const USplineComponent* Spline, FGeometryScriptSplineSamplingOptions SamplingOptions, TArray<FVector>& OutPositions, TArray<double>& OutDistances)
	{
		// this function does error tolerance sampling so we expect the options to match that
		ensure(SamplingOptions.SampleSpacing == EGeometryScriptSampleSpacing::ErrorTolerance);

		bool bIsLoop = Spline->IsClosedLoop() && SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::FullSpline;
		float SquaredErrorTolerance = FMath::Max(KINDA_SMALL_NUMBER, SamplingOptions.ErrorTolerance * SamplingOptions.ErrorTolerance);
		float UseRangeStart, UseRangeEnd;
		bool bIsDistanceRange;
		GetRangeFromSamplingOptions(Spline, SamplingOptions, UseRangeStart, UseRangeEnd, bIsDistanceRange);
		if (bIsDistanceRange)
		{
			bool bAllowWrap = SamplingOptions.RangeMethod != EGeometryScriptEvaluateSplineRange::FullSpline;
			Spline->ConvertSplineToPolyline_InDistanceRange(
				SamplingOptions.CoordinateSpace, SquaredErrorTolerance, UseRangeStart, UseRangeEnd, OutPositions, OutDistances, bAllowWrap);
		}
		else
		{
			bool bConstantSpeed = SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::TimeRange_ConstantSpeed;
			Spline->ConvertSplineToPolyline_InTimeRange(
				SamplingOptions.CoordinateSpace, SquaredErrorTolerance, UseRangeStart, UseRangeEnd, bConstantSpeed, OutPositions, OutDistances, true);
		}
		checkSlow(OutPositions.Num() == OutDistances.Num());
		if (bIsLoop && !OutPositions.IsEmpty() && !OutDistances.IsEmpty())
		{
			// delete the duplicate end-point for loops
			OutPositions.RemoveAt(OutPositions.Num() - 1);
			OutDistances.RemoveAt(OutDistances.Num() - 1);
		}

		return bIsLoop;
	}

	void SampleSplinePositions(const USplineComponent* Spline, const FGeometryScriptSplineSamplingOptions& SamplingOptions, TArray<FVector>& OutPositions)
	{
		OutPositions.Reset();
		if (SamplingOptions.SampleSpacing == EGeometryScriptSampleSpacing::ErrorTolerance)
		{
			TArray<double> Distances_Unused;
			ErrorBasedSampleInRange(Spline, SamplingOptions, OutPositions, Distances_Unused);
		}
		else
		{
			OutPositions.Reserve(FMath::Max(2, SamplingOptions.NumSamples));
			IterateSamplesInRange(
				Spline,
				SamplingOptions,
				true,
				[&OutPositions](const FVector& Pos)
				{
					OutPositions.Add(Pos);
				},
				false,
				[](float) {});
		}
	}

} // namespace UE::Private::SplineSampling
