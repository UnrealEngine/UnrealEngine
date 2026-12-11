// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Variant.h"

#include "Core/CascadeNiagaraConversionTypes.h"

class UCascadeConvScriptInput;
class UDistribution;
class UParticleModuleTypeDataBase;
struct FRawDistributionVector;
struct FRichCurve;

namespace CascadeConv
{
	/** Default of User.<Name>_Low in LowWithMarkerValue mode; Blueprints only overwrite it when passing a Rand type. */
	inline constexpr float RandomParameterUnsetLowValue = 1000000000.0f;

	/** Seconds per step of the integer Emitter.CascadeEmitterTime. */
	inline constexpr float EmitterTimeSecondsPerStep = 0.0001f;

	/** Options controlling how a Cascade distribution is converted to a Niagara script input (port of DistributionConversionOptions). */
	struct FDistributionConversionOptions
	{
		enum class EVectorComponent : uint8 { None, X, Y, Z };

		FDistributionConversionOptions();

		// Optional target script input width (Float/Vec2/Vec3). Unset == match the distribution's own width.
		TOptional<ECascadeConvScriptInputType> TargetTypeWidth;

		// Optional single vector component to extract. None == whole value.
		EVectorComponent TargetVectorComponent = EVectorComponent::None;

		// How do we want to index into the curve
		// You can provide either an FName and UCascadeConvScriptInput
		TVariant<FName, UCascadeConvScriptInput*> CurveIndex;

		// Whether to honour the distribution's locked-axes flags (recursing through a SplitVector).
		bool bEvaluateLockedAxes = true;

		// Whether to allow optimising a curve with <=1 points down to a constant.
		bool bOptimizeCurveEvaluation = true;

		// Optional per-vector swizzle indices for divergent dual locked axes (0..2 entries, each an FVector of indices).
		TArray<FVector> SpecificCurveKeyIndices;

		bool bEvaluateSpawnOnly = false;
	};

	/** Resolve the Cascade distribution's type + value type. */
	void GetDistributionType(UDistribution* Distribution, ECascadeConvDistributionType& OutType, ECascadeConvDistributionValueType& OutValueType);

	/** Min/max of a distribution's value range (float values use only .X). bOutSuccess is false for parameter distributions. */
	void GetDistributionMinMaxValues(UDistribution* Distribution, bool& bOutSuccess, FVector& OutMinValue, FVector& OutMaxValue);

	/**
	 * Extract a Cascade curve distribution's per-channel keys as FRichCurves, preserving the original key times/tangents
	 * (not resampled). Returns the channel count: 1 for a float curve, 3 for a vector curve, 0 if not a curve distribution.
	 * Uniform (min/max) curves collapse to the mean of their two edges.
	 */
	int32 ExtractCurveChannels(UDistribution* Distribution, TArray<FRichCurve>& OutChannelCurves);

	/** True if a const/uniform distribution always equals Value (a vector distribution is compared against (V,V,V)). */
	bool DistributionAlwaysEqualsFloat(UDistribution* Distribution, float Value);

	/** True if a single component of a const/uniform vector distribution always equals Value. */
	bool DistributionComponentAlwaysEquals(UDistribution* Distribution, float Value, FDistributionConversionOptions::EVectorComponent Component);

	/** Build a random-range dynamic input over two scalar/vector values (constant when min == max). */
	UCascadeConvScriptInput* CreateScriptInputRandomRangeFloat(float Min, float Max, const FDistributionConversionOptions& Options = {});
	UCascadeConvScriptInput* CreateScriptInputRandomRangeVector(const FVector& Min, const FVector& Max, const FDistributionConversionOptions& Options = {});

	/** Create a Niagara script input mirroring the behaviour of a Cascade distribution. */
	UCascadeConvScriptInput* CreateScriptInputForDistribution(UDistribution* Distribution, const FDistributionConversionOptions& Options);

	/** Convenience overload for the common case: convert a distribution specifying only the curve index attribute
	 *  (e.g. "Emitter.LoopedAge" for spawn/emitter-time modules, "Particles.NormalizedAge" for over-life). */
	UCascadeConvScriptInput* CreateScriptInputForDistribution(UDistribution* Distribution, FName CurveIndex);

	/**
	 * GPU-sprite emitters store initial size normalized to MaxSize (the largest component of StartSize's Max vector) and
	 * clamp any component that exceeds it; CPU sprites do not. This only applies to GPU sprite type data. For a GPU type-data
	 * emitter whose StartSize has a component above that cap (e.g. an authored Min > Max), fills OutMin/OutMax with the
	 * clamped constant/uniform range and returns true. Returns false for non-GPU type data, curves/parameters, or a size
	 * already within the cap (leave the size unchanged in those cases).
	 */
	bool GetClampedGpuSpriteStartSize(UParticleModuleTypeDataBase* TypeData, FRawDistributionVector& StartSize, FVector& OutMin, FVector& OutMax);
}
