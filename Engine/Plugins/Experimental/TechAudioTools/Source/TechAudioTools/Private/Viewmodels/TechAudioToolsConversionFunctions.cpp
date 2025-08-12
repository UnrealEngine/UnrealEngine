// Copyright Epic Games, Inc. All Rights Reserved.

#include "Viewmodels/TechAudioToolsConversionFunctions.h"

#include "CommonNumericTextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TechAudioToolsConversionFunctions)

FText UTechAudioToolsConversionFunctions::GetFloatValueFormatted(const float InValue, const ETechAudioToolsFloatUnit DisplayUnit, const FCommonNumberFormattingOptions InFormat)
{
	FText FormattedFloat;
	FText FloatUnitLabel;

	FNumberFormattingOptions Format;
	Format.RoundingMode = InFormat.RoundingMode;
	Format.AlwaysSign = InFormat.AlwaysSign;
	Format.UseGrouping = InFormat.UseGrouping;
	Format.MinimumIntegralDigits = InFormat.MinimumIntegralDigits;
	Format.MinimumFractionalDigits = InFormat.MinimumFractionalDigits;
	Format.MaximumFractionalDigits = InFormat.MaximumFractionalDigits;

	switch (DisplayUnit)
	{
	case ETechAudioToolsFloatUnit::None:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		break;
	case ETechAudioToolsFloatUnit::Decibels:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		FloatUnitLabel = FText::FromString(TEXT(" dB"));
		break;
	case ETechAudioToolsFloatUnit::Hertz:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		FloatUnitLabel = FText::FromString(TEXT(" Hz"));
		break;
	case ETechAudioToolsFloatUnit::Semitones:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		break;
	case ETechAudioToolsFloatUnit::TimeSeconds:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		FloatUnitLabel = FText::FromString(TEXT("s"));
		break;
	case ETechAudioToolsFloatUnit::TimeMilliseconds:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		FloatUnitLabel = FText::FromString(TEXT("ms"));
		break;
	case ETechAudioToolsFloatUnit::Degrees:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		FloatUnitLabel = FText::FromString(TEXT("°"));
		break;
	case ETechAudioToolsFloatUnit::Multiplier:
		FormattedFloat = FText::AsNumber(InValue, &Format);
		FloatUnitLabel = FText::FromString(TEXT("x"));
		break;
	case ETechAudioToolsFloatUnit::Pan:
		static constexpr float KCenterEpsilon = 0.005f;
		if (FMath::IsNearlyZero(InValue, KCenterEpsilon))
		{
			FormattedFloat  = FText::FromString(TEXT(""));
			FloatUnitLabel  = FText::FromString(TEXT("C"));
		}
		else if (InValue < 0.f)
		{
			FormattedFloat  = FText::AsNumber(FMath::Abs(InValue), &Format);
			FloatUnitLabel  = FText::FromString(TEXT(" L"));
		}
		else
		{
			FormattedFloat  = FText::AsNumber(FMath::Abs(InValue), &Format);
			FloatUnitLabel  = FText::FromString(TEXT(" R"));
		}
		break;
	}

	return FText::Format(FText::FromString(TEXT("{0}{1}")), FormattedFloat, FloatUnitLabel);
}
