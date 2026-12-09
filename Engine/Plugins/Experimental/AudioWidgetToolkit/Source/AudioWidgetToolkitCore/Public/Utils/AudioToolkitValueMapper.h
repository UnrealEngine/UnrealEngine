// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Function.h"

#include "AudioToolkitValueMapper.generated.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

UENUM(BlueprintType)
enum class EAudioToolkitValueMapping : uint8
{
	Linear,
	Decibels,
	Frequency,
	Custom
};

// A widget's user-facing value range, named for travel; Start > End is an intentional inverted control.
USTRUCT(BlueprintType)
struct FAudioToolkitValueRange
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Value")
	float Start = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Value")
	float End = 1.0f;
};

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Converts between a widget's two value spaces: NormalizedValue (0..1 travel position)
	 * and Value (user-facing units defined by a range, a mapping mode, and an optional step grid).
	 *
	 * Range.Start > Range.End is an intentional inverted control, honored by the built-in modes.
	 * Custom mode takes any function of travel f: [0,1] -> value; the function's output defines the value range (the configured Range is ignored).
	 *
	 * Monotonic functions (either direction) map exactly; direction-changing ones degrade to their monotonic envelope with a warning.
	 * Non-finite function output degrades to the sampled look-up table, holding the last finite sample, with a warning.
	 */
	class FAudioToolkitValueMapper
	{
	public:
		// Applies the mapping configuration. InStepSize <= 0 means continuous. InCurveExponent (> 1) flattens the response toward linear display units.
		// < 1 exaggerates the mode's curve; Decibels/Frequency only.
		UE_API void Configure(EAudioToolkitValueMapping InMapping, const FAudioToolkitValueRange& InRange, float InStepSize, float InCurveExponent = 1.0f);

		// Sets the Custom-mode mapping function. Sampled immediately into the look-up table (LUT) and classified by direction.
		// A null function resets Custom mode to the identity mapping.
		UE_API void SetCustomMapping(TFunction<float(float)> InMappingFunction);

		// NormalizedValue (0..1) to Value (units), quantized to the step grid when discrete.
		UE_API float ToValue(float InNormalizedValue) const;

		// Value (units) to NormalizedValue (0..1), quantizing to the step grid first when discrete.
		UE_API float ToNormalized(float InValue) const;

		// Value (units) to NormalizedValue (0..1) without the step-grid snap, clamped to the range; for markings that must sit at exact values.
		UE_API float ToNormalizedContinuous(float InValue) const;

		// Grid index of the given value, counted from travel start; INDEX_NONE when continuous.
		UE_API int32 GetStepIndex(float InValue) const;

		// Value at the given grid index, clamped to the grid; Range.Start when continuous.
		UE_API float GetValueForStepIndex(int32 InStepIndex) const;

		// Number of grid points; 0 when continuous.
		UE_API int32 GetNumSteps() const;

		// The effective value range, travel start to travel end: the configured Range for the built-in modes, the mapping curve's output range in Custom mapping.
		UE_API FAudioToolkitValueRange GetEffectiveRange() const;

		bool IsDiscrete() const { return StepSize > 0.0f; }

		EAudioToolkitValueMapping GetMapping() const { return Mapping; }

		// Grid step in value units; 0 when continuous.
		float GetStepSize() const { return StepSize; }

	private:
		// Forward mapping evaluation: raw function when monotonic with finite samples, look-up table (LUT) otherwise.
		float EvaluateMapping(float InTravelFraction) const;

		// Inverse mapping evaluation via direction-aware binary search on the look-up table (LUT).
		float InvertMapping(float InMappedValue) const;

		// Curve-exponent warp of the un-inverted travel parameter (Decibels/Frequency only), and its exact inverse.
		float ApplyCurveExponent(float InTravelFraction) const;
		float RemoveCurveExponent(float InCurvedFraction) const;

		// Snaps a range-clamped copy of the value to the step grid; callers gate on IsDiscrete().
		float Quantize(float InValue) const;

		// Direction-changing curves degrade to their monotonic envelope.
		void BuildMappingLookupTable();

		// Replaces the configured range with the mapping function's output range (Custom mapping).
		void SetRangeFromCustomMapping();

		// Sorted range bounds; RangeStart/RangeEnd keep the travel direction.
		float GetRangeMin() const { return FMath::Min(RangeStart, RangeEnd); }
		float GetRangeMax() const { return FMath::Max(RangeStart, RangeEnd); }

		EAudioToolkitValueMapping Mapping = EAudioToolkitValueMapping::Linear;

		float RangeStart = 0.0f;
		float RangeEnd   = 1.0f;

		bool bInverted = false;

		float StepSize      = 0.0f;
		float CurveExponent = 1.0f;

		TFunction<float(float)> CustomMappingFunction;

		TArray<float> MappingLUT;

		bool bMappingDecreasing   = false;
		bool bMappingUsesEnvelope = false;
	};
}

#undef UE_API
