// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesTime.h"

#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/FrameNumber.h"
#include "USDCurvesConversion.h"

namespace UE::USDCurves::Time
{
	namespace TimePrivate
	{
		/** The mapping's tick resolution; an invalid one counts as the default. */
		FFrameRate TickRate(const FTimeMapping& Mapping)
		{
			return Mapping.TickResolution.Numerator > 0 && Mapping.TickResolution.Denominator > 0 ? Mapping.TickResolution : FTimeMapping().TickResolution;
		}

		/** Ticks as a time code. */
		double TicksToTimeCode(double Ticks, const FTimeMapping& Mapping)
		{
			const FFrameRate Rate = TickRate(Mapping);
			return Mapping.TimeCodeAtSecondZero + Ticks * Mapping.TimeCodesPerSecond * Rate.Denominator / Rate.Numerator;
		}

		/** The value in scientific notation with a number of significant digits, from 1 to 9. */
		FString FormatSignificant(double Value, int32 Digits)
		{
			switch (Digits)
			{
			case 1: return FString::Printf(TEXT("%.0e"), Value);
			case 2: return FString::Printf(TEXT("%.1e"), Value);
			case 3: return FString::Printf(TEXT("%.2e"), Value);
			case 4: return FString::Printf(TEXT("%.3e"), Value);
			case 5: return FString::Printf(TEXT("%.4e"), Value);
			case 6: return FString::Printf(TEXT("%.5e"), Value);
			case 7: return FString::Printf(TEXT("%.6e"), Value);
			case 8: return FString::Printf(TEXT("%.7e"), Value);
			default: return FString::Printf(TEXT("%.8e"), Value);
			}
		}

		/** A subframe's digits after the decimal point: the fewest significant digits that read back as the same float, without an exponent. */
		FString FormatFraction(float Subframe)
		{
			FString Scientific;
			for (int32 Digits = 1; Digits <= 9; ++Digits)
			{
				Scientific = FormatSignificant(Subframe, Digits);
				if (static_cast<float>(FCString::Atod(*Scientific)) == Subframe)
				{
					break;
				}
			}
			FString Mantissa;
			FString ExponentText;
			if (!Scientific.Split(TEXT("e"), &Mantissa, &ExponentText))
			{
				return FString();
			}
			const int32 Exponent = FCString::Atoi(*ExponentText);
			const FString Digits = Mantissa.Replace(TEXT("."), TEXT(""));
			FString Fraction = Exponent < 0 ? FString::ChrN(-Exponent - 1, TEXT('0')) + Digits : Digits.RightChop(Exponent + 1);
			while (Fraction.EndsWith(TEXT("0")))
			{
				Fraction.LeftChopInline(1);
			}
			return Fraction;
		}

		/** Whether the text is one to nine digits. */
		bool IsWholeNumber(const FString& Text)
		{
			if (Text.IsEmpty() || Text.Len() > 9)
			{
				return false;
			}
			for (const TCHAR Character : Text)
			{
				if (!FChar::IsDigit(Character))
				{
					return false;
				}
			}
			return true;
		}
	}

	double SecondsToTicks(double Seconds, const FTimeMapping& Mapping)
	{
		const FFrameRate Rate = TimePrivate::TickRate(Mapping);
		return FMath::RoundToDouble(Seconds * Rate.Numerator / Rate.Denominator);
	}

	double TicksToSeconds(double Ticks, const FTimeMapping& Mapping)
	{
		const FFrameRate Rate = TimePrivate::TickRate(Mapping);
		return Ticks * Rate.Denominator / Rate.Numerator;
	}

	double TimeCodeToTicks(double TimeCode, const FTimeMapping& Mapping)
	{
		const FFrameRate Rate = TimePrivate::TickRate(Mapping);
		return FMath::RoundToDouble((TimeCode - Mapping.TimeCodeAtSecondZero) * Rate.Numerator / (Mapping.TimeCodesPerSecond * Rate.Denominator));
	}

	double KeyTimeCode(double Seconds, const FTimeMapping& Mapping)
	{
		return TimePrivate::TicksToTimeCode(SecondsToTicks(Seconds, Mapping), Mapping);
	}

	double SecondsToTimeCode(double Seconds, const FTimeMapping& Mapping)
	{
		return Mapping.TimeCodeAtSecondZero + Seconds * Mapping.TimeCodesPerSecond;
	}

	double TimeCodeToSeconds(double TimeCode, const FTimeMapping& Mapping)
	{
		return (TimeCode - Mapping.TimeCodeAtSecondZero) / Mapping.TimeCodesPerSecond;
	}

	FString FormatTimecode(const FTimecode& Timecode)
	{
		const bool bNegative = Timecode.Hours < 0 || Timecode.Minutes < 0 || Timecode.Seconds < 0 || Timecode.Frames < 0;
		FString Text = FString::Printf(TEXT("%s%02d:%02d:%02d%c%02d"), bNegative ? TEXT("-") : TEXT(""), FMath::Abs(Timecode.Hours), FMath::Abs(Timecode.Minutes),
			FMath::Abs(Timecode.Seconds), Timecode.bDropFrameFormat ? TEXT(';') : TEXT(':'), FMath::Abs(Timecode.Frames));
		if (Timecode.Subframe != 0.0f)
		{
			const FString Fraction = TimePrivate::FormatFraction(Timecode.Subframe);
			if (!Fraction.IsEmpty())
			{
				Text += TEXT(".") + Fraction;
			}
		}
		return Text;
	}

	bool ParseTimecode(const FString& Text, FTimecode& OutTimecode)
	{
		int32 Fields[4] = {};
		bool bDropFrame = false;
		const int32 Length = Text.Len();
		const bool bNegative = Length > 0 && Text[0] == TEXT('-');
		int32 Position = bNegative ? 1 : 0;
		for (int32 FieldIndex = 0; FieldIndex < 4; ++FieldIndex)
		{
			const int32 Start = Position;
			while (Position < Length && FChar::IsDigit(Text[Position]))
			{
				++Position;
			}
			const FString Digits = Text.Mid(Start, Position - Start);
			if (!TimePrivate::IsWholeNumber(Digits))
			{
				return false;
			}
			Fields[FieldIndex] = FCString::Atoi(*Digits);
			if (FieldIndex < 3)
			{
				if (Position >= Length)
				{
					return false;
				}
				const TCHAR Separator = Text[Position];
				if (Separator == TEXT(';') && FieldIndex == 2)
				{
					bDropFrame = true;
				}
				else if (Separator != TEXT(':'))
				{
					return false;
				}
				++Position;
			}
		}

		float Subframe = 0.0f;
		if (Position < Length)
		{
			if (Text[Position] != TEXT('.'))
			{
				return false;
			}
			const int32 FractionStart = Position + 1;
			Position = FractionStart;
			while (Position < Length && FChar::IsDigit(Text[Position]))
			{
				++Position;
			}
			if (Position == FractionStart || Position != Length)
			{
				return false;
			}
			Subframe = static_cast<float>(FCString::Atod(*(FString(TEXT("0.")) + Text.Mid(FractionStart))));
		}

		const int32 Sign = bNegative ? -1 : 1;
		OutTimecode = FTimecode(Sign * Fields[0], Sign * Fields[1], Sign * Fields[2], Sign * Fields[3], bDropFrame);
		OutTimecode.Subframe = Subframe;
		return true;
	}

	FString FormatRate(const FFrameRate& Rate)
	{
		return FString::Printf(TEXT("%d/%d"), Rate.Numerator, Rate.Denominator);
	}

	bool ParseRate(const FString& Text, FFrameRate& OutRate)
	{
		FString NumeratorText;
		FString DenominatorText;
		if (!Text.Split(TEXT("/"), &NumeratorText, &DenominatorText) || !TimePrivate::IsWholeNumber(NumeratorText) || !TimePrivate::IsWholeNumber(DenominatorText))
		{
			return false;
		}
		const int32 Numerator = FCString::Atoi(*NumeratorText);
		const int32 Denominator = FCString::Atoi(*DenominatorText);
		if (Numerator <= 0 || Denominator <= 0)
		{
			return false;
		}
		OutRate = FFrameRate(Numerator, Denominator);
		return true;
	}
}

namespace UE::USDCurves
{
	FFrameNumber SecondsToTick(double Seconds, const FTimeMapping& Mapping)
	{
		const double Ticks = FMath::Clamp(Time::SecondsToTicks(Seconds, Mapping), static_cast<double>(TNumericLimits<int32>::Min()),
			static_cast<double>(TNumericLimits<int32>::Max()));
		return FFrameNumber(static_cast<int32>(Ticks));
	}

	double TickToSeconds(FFrameNumber Tick, const FTimeMapping& Mapping)
	{
		return Time::TicksToSeconds(static_cast<double>(Tick.Value), Mapping);
	}
}
