// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitValueMapper.h"

#include "Algo/BinarySearch.h"
#include "AudioWidgetToolkitCoreLog.h"
#include "DSP/Dsp.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Greater.h"

namespace UE::Audio::WidgetToolkit
{
	void FAudioToolkitValueMapper::Configure(EAudioToolkitValueMapping InMapping, const FAudioToolkitValueRange& InRange, float InStepSize, float InCurveExponent)
	{
		Mapping = InMapping;

		CurveExponent = FMath::Clamp(InCurveExponent, 0.1f, 10.0f);

		// Negative step is an authoring accident; treat as continuous.
		StepSize = FMath::Max(InStepSize, 0.0f);

		// The configured range is ignored in Custom mapping; the curve's output defines it.
		if (Mapping == EAudioToolkitValueMapping::Custom)
		{
			SetRangeFromCustomMapping();
		}
		else
		{
			RangeStart = InRange.Start;
			RangeEnd   = InRange.End;

			if (Mapping == EAudioToolkitValueMapping::Decibels)
			{
				// Practical decibel bounds, well within the range where ConvertToLinear/ConvertToDecibels stay finite.
				constexpr float MinDecibels = -160.0f;
				constexpr float MaxDecibels = 160.0f;

				RangeStart = FMath::Clamp(RangeStart, MinDecibels, MaxDecibels);
				RangeEnd   = FMath::Clamp(RangeEnd,   MinDecibels, MaxDecibels);
			}
			else if (Mapping == EAudioToolkitValueMapping::Frequency)
			{
				constexpr float MinFrequency = 0.01f;

				RangeStart = FMath::Max(RangeStart, MinFrequency);
				RangeEnd   = FMath::Max(RangeEnd,   MinFrequency);
			}

			bInverted = RangeStart > RangeEnd;
		}
	}

	void FAudioToolkitValueMapper::SetCustomMapping(TFunction<float(float)> InMappingFunction)
	{
		// Clearing an already-identity mapping needs no rebuild; callers push a null mapping on every settings sync.
		if (!InMappingFunction.IsSet() && !CustomMappingFunction.IsSet())
		{
			return;
		}

		CustomMappingFunction = MoveTemp(InMappingFunction);

		BuildMappingLookupTable();

		if (Mapping == EAudioToolkitValueMapping::Custom)
		{
			SetRangeFromCustomMapping();
		}
	}

	float FAudioToolkitValueMapper::ToValue(float InNormalizedValue) const
	{
		const float ClampedNormalizedValue = FMath::Clamp(InNormalizedValue, 0.0f, 1.0f);

		const float CurvedTravel = ApplyCurveExponent(bInverted ? 1.0f - ClampedNormalizedValue : ClampedNormalizedValue);

		const float RangeMin = GetRangeMin();
		const float RangeMax = GetRangeMax();

		float Value = RangeMin;

		switch (Mapping)
		{
			case EAudioToolkitValueMapping::Linear:
				Value = FMath::Lerp(RangeMin, RangeMax, CurvedTravel);
				break;

			case EAudioToolkitValueMapping::Decibels:
			{
				const float LinMin = ::Audio::ConvertToLinear(RangeMin);
				const float LinMax = ::Audio::ConvertToLinear(RangeMax);

				Value = FMath::Clamp(::Audio::ConvertToDecibels(FMath::Lerp(LinMin, LinMax, CurvedTravel)), RangeMin, RangeMax);

				break;
			}

			case EAudioToolkitValueMapping::Frequency:
			{
				// Log-frequency lerp computed directly: Audio::GetLogFrequencyClamped floors Loge(Range.X) at ~0, silently pinning sub-1 Hz range starts to 1 Hz.
				const float LogMin = FMath::Loge(RangeMin);
				const float LogMax = FMath::Loge(RangeMax);

				Value = FMath::Clamp(FMath::Exp(FMath::Lerp(LogMin, LogMax, CurvedTravel)), RangeMin, RangeMax);

				break;
			}

			case EAudioToolkitValueMapping::Custom:
				// The mapping function's output is the value; clamped because a raw function can overshoot between samples.
				Value = FMath::Clamp(EvaluateMapping(CurvedTravel), RangeMin, RangeMax);
				break;
		}

		return IsDiscrete() ? Quantize(Value) : Value;
	}

	float FAudioToolkitValueMapper::ToNormalized(float InValue) const
	{
		// Quantize and ToNormalizedContinuous both clamp to the range.
		return ToNormalizedContinuous(IsDiscrete() ? Quantize(InValue) : InValue);
	}

	float FAudioToolkitValueMapper::ToNormalizedContinuous(float InValue) const
	{
		const float RangeMin = GetRangeMin();
		const float RangeMax = GetRangeMax();

		const float Value = FMath::Clamp(InValue, RangeMin, RangeMax);

		float TravelFraction = 0.0f;

		// Exact comparison: an absolute near-equality tolerance would pin legitimately narrow ranges to travel start.
		if (RangeMin != RangeMax)
		{
			float CurvedTravel = 0.0f;

			switch (Mapping)
			{
				case EAudioToolkitValueMapping::Linear:
					CurvedTravel = (Value - RangeMin) / (RangeMax - RangeMin);
					break;

				case EAudioToolkitValueMapping::Decibels:
				{
					const float LinMin  = ::Audio::ConvertToLinear(RangeMin);
					const float LinSpan = ::Audio::ConvertToLinear(RangeMax) - LinMin;

					// A decibel range narrower than the linear values' float precision collapses to a zero span; pin to travel start instead of dividing by it.
					CurvedTravel = (LinSpan == 0.0f) ? 0.0f : (::Audio::ConvertToLinear(Value) - LinMin) / LinSpan;

					break;
				}

				case EAudioToolkitValueMapping::Frequency:
				{
					// Log-frequency inverse computed directly: Audio::GetLinearFrequencyClamped floors Loge(Range.X) at ~0, breaking sub-1 Hz range starts.
					const float LogMin  = FMath::Loge(RangeMin);
					const float LogSpan = FMath::Loge(RangeMax) - LogMin;

					CurvedTravel = (LogSpan == 0.0f) ? 0.0f : (FMath::Loge(Value) - LogMin) / LogSpan;

					break;
				}

				case EAudioToolkitValueMapping::Custom:
					CurvedTravel = InvertMapping(Value);
					break;
			}

			TravelFraction = RemoveCurveExponent(CurvedTravel);
		}

		TravelFraction = FMath::Clamp(TravelFraction, 0.0f, 1.0f);

		return bInverted ? 1.0f - TravelFraction : TravelFraction;
	}

	int32 FAudioToolkitValueMapper::GetStepIndex(float InValue) const
	{
		if (!IsDiscrete())
		{
			return INDEX_NONE;
		}

		const float Direction = (RangeEnd >= RangeStart) ? 1.0f : -1.0f;
		const float DistanceFromStart = (FMath::Clamp(InValue, GetRangeMin(), GetRangeMax()) - RangeStart) * Direction;

		// Clamped in double first: a fine step over a wide range can exceed int32, where a direct RoundToInt is undefined.
		const double RawStepIndex = FMath::RoundToDouble(static_cast<double>(DistanceFromStart) / StepSize);

		return static_cast<int32>(FMath::Clamp(RawStepIndex, 0.0, static_cast<double>(GetNumSteps() - 1)));
	}

	float FAudioToolkitValueMapper::GetValueForStepIndex(int32 InStepIndex) const
	{
		if (!IsDiscrete())
		{
			return RangeStart;
		}

		const float Direction = (RangeEnd >= RangeStart) ? 1.0f : -1.0f;
		const int32 StepIndex = FMath::Clamp(InStepIndex, 0, GetNumSteps() - 1);

		return RangeStart + StepIndex * Direction * StepSize;
	}

	int32 FAudioToolkitValueMapper::GetNumSteps() const
	{
		if (!IsDiscrete())
		{
			return 0;
		}

		// The epsilon keeps exact-multiple ranges (e.g. 0..1 step 0.1, or 0..0.9 step 0.3) from losing their top step to float rounding;
		// it must scale with the quotient because the float32 range and step carry relative error (~1e-7), which no fixed absolute
		// epsilon covers across magnitudes. The double clamp keeps a fine step over a wide range from overflowing int32.
		const double ExactNumIntervals = static_cast<double>(FMath::Abs(RangeEnd - RangeStart)) / StepSize;
		const double NumGridSteps = FMath::FloorToDouble(ExactNumIntervals * (1.0 + UE_DOUBLE_KINDA_SMALL_NUMBER)) + 1.0;

		return static_cast<int32>(FMath::Clamp(NumGridSteps, 1.0, static_cast<double>(MAX_int32)));
	}

	float FAudioToolkitValueMapper::EvaluateMapping(float InTravelFraction) const
	{
		const float TravelFraction = FMath::Clamp(InTravelFraction, 0.0f, 1.0f);

		if (bMappingUsesEnvelope && MappingLUT.Num() >= 2)
		{
			const float Position = TravelFraction * (MappingLUT.Num() - 1);

			const int32 Index = FMath::Clamp(FMath::FloorToInt(Position), 0, MappingLUT.Num() - 2);
			const float Frac  = Position - Index;

			return FMath::Lerp(MappingLUT[Index], MappingLUT[Index + 1], Frac);
		}
		else if (CustomMappingFunction.IsSet())
		{
			return CustomMappingFunction(TravelFraction);
		}

		return TravelFraction;
	}

	float FAudioToolkitValueMapper::InvertMapping(float InMappedValue) const
	{
		if (MappingLUT.Num() < 2)
		{
			return FMath::Clamp(InMappedValue, 0.0f, 1.0f);
		}

		const float First = MappingLUT[0];
		const float Last  = MappingLUT.Last();

		// Values outside the mapping's output span pin to the corresponding end of travel.
		const bool bPinsToTravelStart = bMappingDecreasing ? (InMappedValue >= First) : (InMappedValue <= First);
		const bool bPinsToTravelEnd   = bMappingDecreasing ? (InMappedValue <= Last)  : (InMappedValue >= Last);

		if (bPinsToTravelStart)
		{
			return 0.0f;
		}
		else if (bPinsToTravelEnd)
		{
			return 1.0f;
		}

		// The LUT is monotonic by construction (envelope-repaired), descending when bMappingDecreasing.
		const int32 UpperIndex = bMappingDecreasing ? Algo::LowerBound(MappingLUT, InMappedValue, TGreater<float>()) : Algo::LowerBound(MappingLUT, InMappedValue);
		const int32 LowerIndex = UpperIndex - 1;

		// Flat segments give a zero denominator; picking a segment fraction of 0 lands on the lowest matching position.
		const float Denominator = MappingLUT[UpperIndex] - MappingLUT[LowerIndex];
		const float SegmentFraction = FMath::IsNearlyZero(Denominator) ? 0.0f : FMath::Clamp((InMappedValue - MappingLUT[LowerIndex]) / Denominator, 0.0f, 1.0f);

		return (LowerIndex + SegmentFraction) / (MappingLUT.Num() - 1);
	}

	float FAudioToolkitValueMapper::ApplyCurveExponent(float InTravelFraction) const
	{
		// CurveExponent > 1 flattens each mode toward linear display units; < 1 exaggerates its curve instead.
		// The exponents mirror because the biases oppose: Decibels crowds the top of travel, Frequency the bottom.
		if (Mapping == EAudioToolkitValueMapping::Decibels)
		{
			return FMath::Pow(InTravelFraction, CurveExponent);
		}
		else if (Mapping == EAudioToolkitValueMapping::Frequency)
		{
			return FMath::Pow(InTravelFraction, 1.0f / CurveExponent);
		}

		return InTravelFraction;
	}

	float FAudioToolkitValueMapper::RemoveCurveExponent(float InCurvedFraction) const
	{
		// Undo the curve exponent; its exact inverse keeps text entry and SetOutputValue round trips lossless.
		if (Mapping == EAudioToolkitValueMapping::Decibels)
		{
			return FMath::Pow(FMath::Clamp(InCurvedFraction, 0.0f, 1.0f), 1.0f / CurveExponent);
		}
		else if (Mapping == EAudioToolkitValueMapping::Frequency)
		{
			return FMath::Pow(FMath::Clamp(InCurvedFraction, 0.0f, 1.0f), CurveExponent);
		}

		return InCurvedFraction;
	}

	float FAudioToolkitValueMapper::Quantize(float InValue) const
	{
		return GetValueForStepIndex(GetStepIndex(InValue));
	}

	void FAudioToolkitValueMapper::SetRangeFromCustomMapping()
	{
		if (MappingLUT.Num() < 2)
		{
			BuildMappingLookupTable();
		}

		RangeStart = MappingLUT[0];
		RangeEnd   = MappingLUT.Last();

		// The mapping function itself carries the direction, so the travel flip stays off to avoid applying it twice.
		bInverted = false;
	}

	FAudioToolkitValueRange FAudioToolkitValueMapper::GetEffectiveRange() const
	{
		return FAudioToolkitValueRange{ .Start = RangeStart, .End = RangeEnd };
	}

	void FAudioToolkitValueMapper::BuildMappingLookupTable()
	{
		constexpr int32 NumLUTSamples = 257;

		MappingLUT.SetNumUninitialized(NumLUTSamples);

		bool bHasNonFiniteSample = false;

		for (int32 Index = 0; Index < NumLUTSamples; ++Index)
		{
			const float TravelFraction = static_cast<float>(Index) / (NumLUTSamples - 1);
			const float Sample = CustomMappingFunction.IsSet() ? CustomMappingFunction(TravelFraction) : TravelFraction;
			const bool bIsFiniteSample = FMath::IsFinite(Sample);

			// A non-finite sample would poison the monotonicity flags, the envelope repair, and the effective range; hold the last finite sample instead.
			bHasNonFiniteSample |= !bIsFiniteSample;
			MappingLUT[Index] = bIsFiniteSample ? Sample : (Index > 0 ? MappingLUT[Index - 1] : 0.0f);
		}

		UE_CLOGF(bHasNonFiniteSample, LogAudioWidgetToolkitCore, Warning, "Custom value mapping function returned non-finite samples; each was replaced with the last finite sample.");

		bool bNonDecreasing = true;
		bool bNonIncreasing = true;

		for (int32 Index = 1; Index < NumLUTSamples; ++Index)
		{
			bNonDecreasing &= MappingLUT[Index] >= MappingLUT[Index - 1];
			bNonIncreasing &= MappingLUT[Index] <= MappingLUT[Index - 1];
		}

		const bool bChangesDirection = !bNonDecreasing && !bNonIncreasing;

		// Sanitized samples only live in the LUT, so a mapping with non-finite samples must evaluate through it rather than the raw function.
		bMappingUsesEnvelope = bChangesDirection || bHasNonFiniteSample;
		bMappingDecreasing   = bMappingUsesEnvelope ? (MappingLUT.Last() < MappingLUT[0]) : bNonIncreasing;

		if (bChangesDirection)
		{
			UE_LOGF(LogAudioWidgetToolkitCore, Warning, "Custom value mapping function changes direction; using its monotonic envelope. Author a monotonic function for exact mapping.");

			// Overall direction decides the envelope: rising mappings hold the running max, falling ones the running min.
			for (int32 Index = 1; Index < NumLUTSamples; ++Index)
			{
				MappingLUT[Index] = bMappingDecreasing ? FMath::Min(MappingLUT[Index], MappingLUT[Index - 1]) : FMath::Max(MappingLUT[Index], MappingLUT[Index - 1]);
			}
		}
	}
}
