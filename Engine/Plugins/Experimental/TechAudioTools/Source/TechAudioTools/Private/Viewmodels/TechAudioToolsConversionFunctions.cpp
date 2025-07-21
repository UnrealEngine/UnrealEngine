// Copyright Epic Games, Inc. All Rights Reserved.

#include "Viewmodels/TechAudioToolsConversionFunctions.h"

#include "TechAudioToolsStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TechAudioToolsConversionFunctions)

FText UTechAudioToolsConversionFunctions::GetFloatValueFormatted(const float InValue, const ETechAudioToolsFloatUnit DisplayUnit)
{
	using namespace TechAudioTools;

	FText FormattedFloat;
	FText FloatUnitLabel;

	switch (DisplayUnit)
	{
	case ETechAudioToolsFloatUnit::None:
		FormattedFloat = FText::AsNumber(InValue, GetDefaultFloatFormat());
		break;
	case ETechAudioToolsFloatUnit::Decibels:
		FormattedFloat = FText::AsNumber(InValue, GetDecibelsFloatFormat());
		FloatUnitLabel = FText::FromString(TEXT(" dB"));
		break;
	case ETechAudioToolsFloatUnit::Hertz:
		FormattedFloat = FText::AsNumber(InValue, GetFrequencyFloatFormat());
		FloatUnitLabel = FText::FromString(TEXT(" Hz"));
		break;
	case ETechAudioToolsFloatUnit::Semitones:
		FormattedFloat = FText::AsNumber(InValue, GetSemitonesFloatFormat());
		break;
	case ETechAudioToolsFloatUnit::TimeSeconds:
		FormattedFloat = FText::AsNumber(InValue, GetSecondsFloatFormat());
		FloatUnitLabel = FText::FromString(TEXT("s"));
		break;
	case ETechAudioToolsFloatUnit::TimeMilliseconds:
		FormattedFloat = FText::AsNumber(InValue, GetMillisecondsFloatFormat());
		FloatUnitLabel = FText::FromString(TEXT("ms"));
		break;
	case ETechAudioToolsFloatUnit::Degrees:
		FormattedFloat = FText::AsNumber(InValue, GetDegreesFloatFormat());
		FloatUnitLabel = FText::FromString(TEXT("°"));
		break;
	case ETechAudioToolsFloatUnit::Multiplier:
		FormattedFloat = FText::AsNumber(InValue, GetMultiplierFloatFormat());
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
			FormattedFloat  = FText::AsNumber(FMath::Abs(InValue), GetPanFloatFormat());
			FloatUnitLabel  = FText::FromString(TEXT(" L"));
		}
		else
		{
			FormattedFloat  = FText::AsNumber(FMath::Abs(InValue), GetPanFloatFormat());
			FloatUnitLabel  = FText::FromString(TEXT(" R"));
		}
		break;
	}

	return FText::Format(FText::FromString(TEXT("{0}{1}")), FormattedFloat, FloatUnitLabel);
}
