// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioInsightsStyle.h"
#include "DSP/Dsp.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Audio::Insights
{
	class AUDIOINSIGHTS_API AudioInsightsUtils
	{
	public:
		static FText ConvertToDecibelsText(const float InAmplitude)
		{
			if (FMath::IsNearlyEqual(InAmplitude, 1.0f))
			{
				return FText::AsNumber(0.0f, FSlateStyle::Get().GetAmpFloatFormat());
			}
			else if (FMath::IsNearlyZero(InAmplitude))
			{
				static const FText MinusInifinityDbText = INVTEXT("-∞");
				return MinusInifinityDbText;
			}

			return FText::AsNumber(::Audio::ConvertToDecibels(InAmplitude), FSlateStyle::Get().GetAmpFloatFormat());
		}
	};
} // namespace UE::Audio::Insights
