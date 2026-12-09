// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

bool CascadeConvStateless::FlattenToCurveVector3(UDistribution* Distribution, FNiagaraDistributionCurveVector3& OutCurve)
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
			ApplyCurveChannels(OutCurve, ENiagaraDistributionMode::NonUniformCurve, MoveTemp(Vector3Channels));
			return true;
		}
	}

	// A curve-only distribution has no constant mode, so represent a constant multiplier as a flat curve.
	{
		FVector Min, Max;
		if (!GetFlatMinMax(Distribution, Min, Max))
		{
			return false;
		}
		TArray<FRichCurve> Vector3Channels;
		Vector3Channels.Add(MakeConstantChannel(static_cast<float>(Min.X)));
		Vector3Channels.Add(MakeConstantChannel(static_cast<float>(Min.Y)));
		Vector3Channels.Add(MakeConstantChannel(static_cast<float>(Min.Z)));
		ApplyCurveChannels(OutCurve, ENiagaraDistributionMode::NonUniformCurve, MoveTemp(Vector3Channels));
		return true;
	}
#else
	return false;
#endif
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

#if WITH_EDITORONLY_DATA
namespace CascadeConvStateless
{
	// One output channel's running product across the size-scale operands. Constants/ranges accumulate into Min/MaxProduct
	// (a constant multiplies both); curve operands multiply into Curve. The final mode is decided once per vector.
	struct FChannelProduct
	{
		float MinProduct = 1.0f;
		float MaxProduct = 1.0f;
		FRichCurve Curve;
		bool bHasRange = false;
		bool bHasCurve = false;
	};

	// Multiply a curve into the channel's running curve product, resampling at the union of both curves' key times.
	static void MultiplyCurveInto(FChannelProduct& Product, const FRichCurve& Curve)
	{
		if (!Product.bHasCurve)
		{
			Product.Curve = Curve;
			Product.bHasCurve = true;
			return;
		}

		TArray<float> Times;
		for (const FRichCurveKey& Key : Product.Curve.Keys)
		{
			Times.AddUnique(Key.Time);
		}
		for (const FRichCurveKey& Key : Curve.Keys)
		{
			Times.AddUnique(Key.Time);
		}
		Times.Sort();

		FRichCurve Merged;
		if (Times.Num() == 0)
		{
			Times.Add(0.0f);
		}
		for (float Time : Times)
		{
			Merged.AddKey(Time, Product.Curve.Eval(Time) * Curve.Eval(Time));
		}
		Product.Curve = MoveTemp(Merged);
	}

	// Fold one Cascade distribution's channel into the running product. Returns false for an unflattenable parameter.
	static bool AccumulateChannel(UDistribution* Distribution, int32 ChannelIndex, FChannelProduct& Product)
	{
		if (IsCurveDistributionType(Distribution))
		{
			TArray<FRichCurve> Channels;
			if (CascadeConv::ExtractCurveChannels(Distribution, Channels) >= 1)
			{
				MultiplyCurveInto(Product, Channels[FMath::Min(ChannelIndex, Channels.Num() - 1)]);
				return true;
			}
		}

		FVector Min, Max;
		if (!GetFlatMinMax(Distribution, Min, Max))
		{
			return false;
		}
		const float MinC = static_cast<float>(Min[ChannelIndex]);
		const float MaxC = static_cast<float>(Max[ChannelIndex]);
		Product.MinProduct *= MinC;
		Product.MaxProduct *= MaxC;
		if (!FMath::IsNearlyEqual(MinC, MaxC))
		{
			Product.bHasRange = true;
		}
		return true;
	}

	// Accumulate every operand into a channel's product; false if any operand is an unflattenable parameter.
	static bool AccumulateChannelProduct(const TArray<UDistribution*>& Distributions, int32 ChannelIndex, FChannelProduct& Product)
	{
		for (UDistribution* Distribution : Distributions)
		{
			if (Distribution != nullptr && !AccumulateChannel(Distribution, ChannelIndex, Product))
			{
				return false;
			}
		}
		return true;
	}

	// Final per-channel curve = curve product (or a flat 1) scaled by the constant/range factor (range folded to midpoint).
	static FRichCurve BuildChannelCurve(const FChannelProduct& Product, bool& bOutLostRangeSpread)
	{
		float Scale = Product.MinProduct;
		if (Product.bHasRange)
		{
			Scale = 0.5f * (Product.MinProduct + Product.MaxProduct);
			bOutLostRangeSpread = true;
		}

		FRichCurve Curve = Product.bHasCurve ? Product.Curve : MakeConstantChannel(1.0f);
		for (FRichCurveKey& Key : Curve.Keys)
		{
			Key.Value *= Scale;
		}
		return Curve;
	}
}
#endif // WITH_EDITORONLY_DATA

bool CascadeConvStateless::ComposeScaleToVector2(const TArray<UDistribution*>& Distributions, FNiagaraDistributionVector2& OutVector, bool& bOutLostRangeSpread)
{
	bOutLostRangeSpread = false;
	if (Distributions.Num() == 0)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	FChannelProduct ChannelX, ChannelY;
	if (!AccumulateChannelProduct(Distributions, 0, ChannelX) || !AccumulateChannelProduct(Distributions, 1, ChannelY))
	{
		return false;
	}

	if (ChannelX.bHasCurve || ChannelY.bHasCurve)
	{
		TArray<FRichCurve> Channels;
		Channels.Add(BuildChannelCurve(ChannelX, bOutLostRangeSpread));
		Channels.Add(BuildChannelCurve(ChannelY, bOutLostRangeSpread));
		ApplyCurveChannels(OutVector, ENiagaraDistributionMode::NonUniformCurve, MoveTemp(Channels));
	}
	else if (ChannelX.bHasRange || ChannelY.bHasRange)
	{
		// NonUniformRange layout: all channel mins, then all channel maxes.
		OutVector.Mode = ENiagaraDistributionMode::NonUniformRange;
		OutVector.ChannelConstantsAndRanges = { ChannelX.MinProduct, ChannelY.MinProduct, ChannelX.MaxProduct, ChannelY.MaxProduct };
		OutVector.UpdateValuesFromDistribution();
	}
	else
	{
		OutVector.InitConstant(FVector2f(ChannelX.MinProduct, ChannelY.MinProduct));
	}
	return true;
#else
	return false;
#endif
}

bool CascadeConvStateless::ComposeScaleToVector3Uniform(const TArray<UDistribution*>& Distributions, FNiagaraDistributionVector3& OutVector, bool& bOutLostRangeSpread)
{
	bOutLostRangeSpread = false;
	if (Distributions.Num() == 0)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	// Cascade mesh scaling is uniform (driven by X), so compose only channel X and mirror it to Y/Z.
	FChannelProduct ChannelX;
	if (!AccumulateChannelProduct(Distributions, 0, ChannelX))
	{
		return false;
	}

	if (ChannelX.bHasCurve)
	{
		TArray<FRichCurve> Channels;
		Channels.Add(BuildChannelCurve(ChannelX, bOutLostRangeSpread));
		ApplyCurveChannels(OutVector, ENiagaraDistributionMode::UniformCurve, MoveTemp(Channels));
	}
	else if (ChannelX.bHasRange)
	{
		OutVector.Mode = ENiagaraDistributionMode::UniformRange;
		OutVector.ChannelConstantsAndRanges = { ChannelX.MinProduct, ChannelX.MaxProduct };
		OutVector.UpdateValuesFromDistribution();
	}
	else
	{
		OutVector.InitConstant(ChannelX.MinProduct);
	}
	return true;
#else
	return false;
#endif
}
