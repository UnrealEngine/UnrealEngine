// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"

namespace TechAudioTools
{
	const FNumberFormattingOptions* GetDefaultFloatFormat()
	{
		static FNumberFormattingOptions DefaultFormat;
		DefaultFormat.RoundingMode = HalfToEven;
		DefaultFormat.AlwaysSign = false;
		DefaultFormat.UseGrouping = true;
		DefaultFormat.MinimumIntegralDigits = 1;
		DefaultFormat.MinimumFractionalDigits = 0;
		DefaultFormat.MaximumFractionalDigits = 2;
		return &DefaultFormat;
	}

	const FNumberFormattingOptions* GetMultiplierFloatFormat()
	{
		static FNumberFormattingOptions MultiplierFormat;
		MultiplierFormat.RoundingMode = HalfToEven;
		MultiplierFormat.AlwaysSign = false;
		MultiplierFormat.UseGrouping = true;
		MultiplierFormat.MinimumIntegralDigits = 1;
		MultiplierFormat.MinimumFractionalDigits = 0;
		MultiplierFormat.MaximumFractionalDigits = 2;
		return &MultiplierFormat;
	}

	const FNumberFormattingOptions* GetDecibelsFloatFormat()
	{
		static FNumberFormattingOptions DecibelsFormat;
		DecibelsFormat.RoundingMode = HalfToEven;
		DecibelsFormat.AlwaysSign = true;
		DecibelsFormat.UseGrouping = true;
		DecibelsFormat.MinimumIntegralDigits = 1;
		DecibelsFormat.MinimumFractionalDigits = 0;
		DecibelsFormat.MaximumFractionalDigits = 2;
		return &DecibelsFormat;
	}

	const FNumberFormattingOptions* GetFrequencyFloatFormat()
	{
		static FNumberFormattingOptions FrequencyFormat;
		FrequencyFormat.RoundingMode = HalfToEven;
		FrequencyFormat.AlwaysSign = false;
		FrequencyFormat.UseGrouping = true;
		FrequencyFormat.MinimumIntegralDigits = 1;
		FrequencyFormat.MinimumFractionalDigits = 0;
		FrequencyFormat.MaximumFractionalDigits = 1;
		return &FrequencyFormat;
	}

	const FNumberFormattingOptions* GetSemitonesFloatFormat()
	{
		static FNumberFormattingOptions SemitonesFormat;
		SemitonesFormat.RoundingMode = HalfToEven;
		SemitonesFormat.AlwaysSign = true;
		SemitonesFormat.UseGrouping = true;
		SemitonesFormat.MinimumIntegralDigits = 1;
		SemitonesFormat.MinimumFractionalDigits = 0;
		SemitonesFormat.MaximumFractionalDigits = 2;
		return &SemitonesFormat;
	}

	const FNumberFormattingOptions* GetSecondsFloatFormat()
	{
		static FNumberFormattingOptions SecondsFormat;
		SecondsFormat.RoundingMode = HalfToEven;
		SecondsFormat.AlwaysSign = false;
		SecondsFormat.UseGrouping = true;
		SecondsFormat.MinimumIntegralDigits = 1;
		SecondsFormat.MinimumFractionalDigits = 0;
		SecondsFormat.MaximumFractionalDigits = 2;
		return &SecondsFormat;
	}

	const FNumberFormattingOptions* GetMillisecondsFloatFormat()
	{
		static FNumberFormattingOptions MillisecondsFormat;
		MillisecondsFormat.RoundingMode = HalfToEven;
		MillisecondsFormat.AlwaysSign = false;
		MillisecondsFormat.UseGrouping = true;
		MillisecondsFormat.MinimumIntegralDigits = 1;
		MillisecondsFormat.MinimumFractionalDigits = 0;
		MillisecondsFormat.MaximumFractionalDigits = 0;
		return &MillisecondsFormat;
	}

	const FNumberFormattingOptions* GetDegreesFloatFormat()
	{
		static FNumberFormattingOptions DegreesFormat;
		DegreesFormat.RoundingMode = HalfToEven;
		DegreesFormat.AlwaysSign = false;
		DegreesFormat.UseGrouping = true;
		DegreesFormat.MinimumIntegralDigits = 1;
		DegreesFormat.MinimumFractionalDigits = 0;
		DegreesFormat.MaximumFractionalDigits = 2;
		return &DegreesFormat;
	}

	const FNumberFormattingOptions* GetPanFloatFormat()
	{
		static FNumberFormattingOptions PanFormat;
		PanFormat.RoundingMode = HalfToEven;
		PanFormat.AlwaysSign = false;
		PanFormat.UseGrouping = true;
		PanFormat.MinimumIntegralDigits = 1;
		PanFormat.MinimumFractionalDigits = 0;
		PanFormat.MaximumFractionalDigits = 1;
		return &PanFormat;
	}
}
