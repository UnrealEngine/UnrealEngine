// Copyright Epic Games, Inc. All Rights Reserved.

#include "Stateless/CascadeConvDistToStateless.h"

#include "Conversion/CascadeNiagaraDistributions.h"

#include "Curves/RichCurve.h"
#include "Stateless/NiagaraStatelessDistribution.h"

namespace CascadeConvStateless
{
	// Resolve a distribution to a flat min/max, rejecting parameter distributions (curves are flattened to their range).
	static bool GetFlatMinMax(UDistribution* Distribution, FVector& OutMin, FVector& OutMax)
	{
		if (Distribution == nullptr)
		{
			return false;
		}

		ECascadeConvDistributionType Type = ECascadeConvDistributionType::NONE;
		ECascadeConvDistributionValueType ValueType = ECascadeConvDistributionValueType::NONE;
		CascadeConv::GetDistributionType(Distribution, Type, ValueType);
		if (Type == ECascadeConvDistributionType::Parameter || Type == ECascadeConvDistributionType::NONE)
		{
			return false;
		}

		bool bSuccess = false;
		CascadeConv::GetDistributionMinMaxValues(Distribution, bSuccess, OutMin, OutMax);
		return bSuccess;
	}
}

bool CascadeConvStateless::FlattenToRangeFloat(UDistribution* Distribution, FNiagaraDistributionRangeFloat& OutRange)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}

	if (FMath::IsNearlyEqual(Min.X, Max.X))
	{
		OutRange.InitConstant(Min.X);
	}
	else
	{
		OutRange.InitRange(Min.X, Max.X);
	}
	return true;
}

bool CascadeConvStateless::FlattenToRangeVector2(UDistribution* Distribution, FNiagaraDistributionRangeVector2& OutRange)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}

	const FVector2f MinValue(static_cast<float>(Min.X), static_cast<float>(Min.Y));
	const FVector2f MaxValue(static_cast<float>(Max.X), static_cast<float>(Max.Y));
	if (MinValue.Equals(MaxValue))
	{
		OutRange.InitConstant(MinValue);
	}
	else
	{
		// FNiagaraDistributionRangeVector2 has no InitRange; set the range fields directly (CalculateRange reads Mode/Min/Max).
		OutRange.Mode = ENiagaraDistributionMode::NonUniformRange;
		OutRange.Min = MinValue;
		OutRange.Max = MaxValue;
	}
	return true;
}

bool CascadeConvStateless::FlattenToRangeVector3(UDistribution* Distribution, FNiagaraDistributionRangeVector3& OutRange)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}

	const FVector3f MinValue(static_cast<float>(Min.X), static_cast<float>(Min.Y), static_cast<float>(Min.Z));
	const FVector3f MaxValue(static_cast<float>(Max.X), static_cast<float>(Max.Y), static_cast<float>(Max.Z));
	if (MinValue.Equals(MaxValue))
	{
		OutRange.InitConstant(MinValue);
	}
	else
	{
		OutRange.InitRange(MinValue, MaxValue);
	}
	return true;
}

bool CascadeConvStateless::FlattenToColor(UDistribution* ColorDistribution, UDistribution* AlphaDistribution, FNiagaraDistributionColor& OutColor)
{
	FVector ColorMin, ColorMax;
	if (!GetFlatMinMax(ColorDistribution, ColorMin, ColorMax))
	{
		return false;
	}

	// Cascade StartColor/StartAlpha are authored in linear 0-1 (fed straight through by the stateful color converter),
	// so no scaling is applied. Alpha is optional and defaults to fully opaque.
	float Alpha = 1.0f;
	if (AlphaDistribution != nullptr)
	{
		FVector AlphaMin, AlphaMax;
		if (GetFlatMinMax(AlphaDistribution, AlphaMin, AlphaMax))
		{
			Alpha = static_cast<float>(AlphaMin.X);
		}
	}

	const FLinearColor Constant(
		static_cast<float>(ColorMin.X),
		static_cast<float>(ColorMin.Y),
		static_cast<float>(ColorMin.Z),
		Alpha);
	OutColor.InitConstant(Constant);
	return true;
}

bool CascadeConvStateless::FlattenToConstFloat(UDistribution* Distribution, FNiagaraDistributionFloat& OutFloat, bool& bOutWasConstant)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	bOutWasConstant = FMath::IsNearlyEqual(Min.X, Max.X);
	OutFloat.InitConstant(static_cast<float>(Min.X));
	return true;
}

bool CascadeConvStateless::FlattenToConstVector2(UDistribution* Distribution, FNiagaraDistributionVector2& OutVector, bool& bOutWasConstant)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	const FVector2f MinValue(static_cast<float>(Min.X), static_cast<float>(Min.Y));
	const FVector2f MaxValue(static_cast<float>(Max.X), static_cast<float>(Max.Y));
	bOutWasConstant = MinValue.Equals(MaxValue);
	OutVector.InitConstant(MinValue);
	return true;
}

bool CascadeConvStateless::FlattenToConstVector3(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector, bool& bOutWasConstant)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	const FVector3f MinValue(static_cast<float>(Min.X), static_cast<float>(Min.Y), static_cast<float>(Min.Z));
	const FVector3f MaxValue(static_cast<float>(Max.X), static_cast<float>(Max.Y), static_cast<float>(Max.Z));
	bOutWasConstant = MinValue.Equals(MaxValue);
	OutVector.InitConstant(MinValue);
	return true;
}

namespace CascadeConvStateless
{
	static bool IsCurveDistributionType(UDistribution* Distribution)
	{
		if (Distribution == nullptr)
		{
			return false;
		}
		ECascadeConvDistributionType Type = ECascadeConvDistributionType::NONE;
		ECascadeConvDistributionValueType ValueType = ECascadeConvDistributionValueType::NONE;
		CascadeConv::GetDistributionType(Distribution, Type, ValueType);
		return Type == ECascadeConvDistributionType::ConstCurve || Type == ECascadeConvDistributionType::UniformCurve;
	}

#if WITH_EDITORONLY_DATA
	// Apply per-channel FRichCurves to a distribution and let the engine bake the runtime LUT (Values) from them. This
	// keeps the original Cascade curve keys (times/tangents) rather than resampling to a fixed key count.
	static void ApplyCurveChannels(FNiagaraDistributionBase& Distribution, ENiagaraDistributionMode Mode, TArray<FRichCurve>&& Channels)
	{
		Distribution.Mode = Mode;
		Distribution.ChannelCurves = MoveTemp(Channels);
		Distribution.UpdateValuesFromDistribution();
	}

	// A single-key flat curve holding a constant value (used when only some channels of a colour are curves).
	static FRichCurve MakeConstantChannel(float Value)
	{
		FRichCurve Curve;
		Curve.AddKey(0.0f, Value);
		return Curve;
	}
#endif
}

bool CascadeConvStateless::FlattenToFloatCurve(UDistribution* Distribution, FNiagaraDistributionFloat& OutFloat)
{
	if (Distribution == nullptr)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	if (IsCurveDistributionType(Distribution))
	{
		TArray<FRichCurve> Channels;
		if (CascadeConv::ExtractCurveChannels(Distribution, Channels) >= 1)
		{
			TArray<FRichCurve> FloatChannel;
			FloatChannel.Add(MoveTemp(Channels[0]));
			ApplyCurveChannels(OutFloat, ENiagaraDistributionMode::UniformCurve, MoveTemp(FloatChannel));
			return true;
		}
	}
#endif

	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	OutFloat.InitConstant(static_cast<float>(Min.X));
	return true;
}

bool CascadeConvStateless::FlattenToVector2Curve(UDistribution* Distribution, FNiagaraDistributionVector2& OutVector)
{
	if (Distribution == nullptr)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	if (IsCurveDistributionType(Distribution))
	{
		TArray<FRichCurve> Channels;
		const int32 NumChannels = CascadeConv::ExtractCurveChannels(Distribution, Channels);
		if (NumChannels >= 1)
		{
			TArray<FRichCurve> Vector2Channels;
			Vector2Channels.Add(Channels[0]);
			Vector2Channels.Add(NumChannels >= 2 ? Channels[1] : Channels[0]);
			ApplyCurveChannels(OutVector, ENiagaraDistributionMode::NonUniformCurve, MoveTemp(Vector2Channels));
			return true;
		}
	}
#endif

	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	OutVector.InitConstant(FVector2f(static_cast<float>(Min.X), static_cast<float>(Min.Y)));
	return true;
}

bool CascadeConvStateless::FlattenToVector3Curve(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector)
{
	if (Distribution == nullptr)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	if (IsCurveDistributionType(Distribution))
	{
		TArray<FRichCurve> Channels;
		const int32 NumChannels = CascadeConv::ExtractCurveChannels(Distribution, Channels);
		if (NumChannels >= 1)
		{
			TArray<FRichCurve> Vector3Channels;
			Vector3Channels.Add(Channels[0]);
			Vector3Channels.Add(NumChannels >= 2 ? Channels[1] : Channels[0]);
			Vector3Channels.Add(NumChannels >= 3 ? Channels[2] : Channels[0]);
			ApplyCurveChannels(OutVector, ENiagaraDistributionMode::NonUniformCurve, MoveTemp(Vector3Channels));
			return true;
		}
	}
#endif

	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	OutVector.InitConstant(FVector3f(static_cast<float>(Min.X), static_cast<float>(Min.Y), static_cast<float>(Min.Z)));
	return true;
}

bool CascadeConvStateless::FlattenToRangeVector3Uniform(UDistribution* Distribution, FNiagaraDistributionRangeVector3& OutRange)
{
	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	// Cascade mesh scale is uniform: drive all axes from X.
	const float MinX = static_cast<float>(Min.X);
	const float MaxX = static_cast<float>(Max.X);
	if (FMath::IsNearlyEqual(MinX, MaxX))
	{
		OutRange.InitConstant(FVector3f(MinX));
	}
	else
	{
		OutRange.InitRange(FVector3f(MinX), FVector3f(MaxX));
	}
	return true;
}

bool CascadeConvStateless::FlattenToVector3CurveUniform(UDistribution* Distribution, FNiagaraDistributionVector3& OutVector)
{
	if (Distribution == nullptr)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	if (IsCurveDistributionType(Distribution))
	{
		TArray<FRichCurve> Channels;
		if (CascadeConv::ExtractCurveChannels(Distribution, Channels) >= 1)
		{
			// A single-channel uniform curve: Y/Z mirror the X curve, matching Cascade's uniform mesh scaling.
			TArray<FRichCurve> UniformChannel;
			UniformChannel.Add(MoveTemp(Channels[0]));
			ApplyCurveChannels(OutVector, ENiagaraDistributionMode::UniformCurve, MoveTemp(UniformChannel));
			return true;
		}
	}
#endif

	FVector Min, Max;
	if (!GetFlatMinMax(Distribution, Min, Max))
	{
		return false;
	}
	OutVector.InitConstant(static_cast<float>(Min.X));
	return true;
}

bool CascadeConvStateless::FlattenToColorCurve(UDistribution* ColorDistribution, UDistribution* AlphaDistribution, FNiagaraDistributionColor& OutColor)
{
	// If neither channel is a curve, a single constant colour is correct.
	if (!IsCurveDistributionType(ColorDistribution) && !IsCurveDistributionType(AlphaDistribution))
	{
		return FlattenToColor(ColorDistribution, AlphaDistribution, OutColor);
	}

#if WITH_EDITORONLY_DATA
	// R/G/B come from the colour distribution's curve keys (or a constant if it isn't a curve).
	TArray<FRichCurve> RGBChannels;
	if (CascadeConv::ExtractCurveChannels(ColorDistribution, RGBChannels) < 3)
	{
		FVector Min, Max;
		if (!GetFlatMinMax(ColorDistribution, Min, Max))
		{
			return false;
		}
		RGBChannels.Reset();
		RGBChannels.Add(MakeConstantChannel(static_cast<float>(Min.X)));
		RGBChannels.Add(MakeConstantChannel(static_cast<float>(Min.Y)));
		RGBChannels.Add(MakeConstantChannel(static_cast<float>(Min.Z)));
	}

	// Alpha comes from its own curve keys (or a constant, defaulting to opaque).
	FRichCurve AlphaChannel;
	TArray<FRichCurve> AlphaChannels;
	if (CascadeConv::ExtractCurveChannels(AlphaDistribution, AlphaChannels) >= 1)
	{
		AlphaChannel = MoveTemp(AlphaChannels[0]);
	}
	else
	{
		float Alpha = 1.0f;
		FVector Min, Max;
		if (GetFlatMinMax(AlphaDistribution, Min, Max))
		{
			Alpha = static_cast<float>(Min.X);
		}
		AlphaChannel = MakeConstantChannel(Alpha);
	}

	TArray<FRichCurve> ColorChannels;
	ColorChannels.Add(MoveTemp(RGBChannels[0]));
	ColorChannels.Add(MoveTemp(RGBChannels[1]));
	ColorChannels.Add(MoveTemp(RGBChannels[2]));
	ColorChannels.Add(MoveTemp(AlphaChannel));
	ApplyCurveChannels(OutColor, ENiagaraDistributionMode::ColorGradient, MoveTemp(ColorChannels));
	return true;
#else
	return FlattenToColor(ColorDistribution, AlphaDistribution, OutColor);
#endif
}
