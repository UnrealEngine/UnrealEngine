// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/StructuredLogFormatSpec.h"

#include "HAL/PlatformMath.h"
#include "Internationalization/Text.h"
#include "Logging/StructuredLogFormat.h"
#include "Misc/AsciiSet.h"
#include "Misc/DateTime.h"
#include "Misc/StringBuilder.h"
#include "Misc/Timespan.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryValue.h"
#include "Utf8/Utf8Iterator.h"
#include <cstdio>

namespace UE::Serialization::Private
{

// Implemented in CompactBinarySerialization.cpp
template <typename CharType>
void AppendQuotedJsonString(TStringBuilderBase<CharType>& Builder, FUtf8StringView Value);

} // UE::Serialization::Private

namespace UE::Logging::Private
{

static void LogJsonFieldValue(FUtf8StringBuilderBase& Out, const FCbFieldView& Field)
{
	if (FCbValue Accessor = Field.GetValue(); Accessor.GetType() == ECbFieldType::String)
	{
		Serialization::Private::AppendQuotedJsonString(Out, Accessor.AsString());
	}
	else
	{
		LogFieldValue(Out, Field);
	}
}

void LogFieldValue(FUtf8StringBuilderBase& Out, const FCbFieldView& Field)
{
	switch (FCbValue Accessor = Field.GetValue(); Accessor.GetType())
	{
	case ECbFieldType::Null:
		Out.Append(ANSITEXTVIEW("null"));
		break;
	case ECbFieldType::Object:
	case ECbFieldType::UniformObject:
		{
			FCbObjectView Object = Accessor.AsObjectView();

			// Use $text if present.
			if (FCbFieldView TextField = Object.FindViewIgnoreCase(ANSITEXTVIEW("$text")); TextField.IsString())
			{
				Out.Append(TextField.AsString());
				break;
			}

			// Use $format for formatting if present.
			if (FCbFieldView FormatField = Object.FindViewIgnoreCase(ANSITEXTVIEW("$format")); FormatField.IsString())
			{
				TUtf8StringBuilder<128> Format(InPlace, FormatField.AsString());
				FInlineLogTemplate Template(*Format, {.bAllowSubObjectReferences = true});
				Template.FormatTo(Out, Object.CreateViewIterator());
				break;
			}

			// Use $locformat/$locns/$loctext for localized formatting if present.
			FCbFieldView LocFormatField = Object.FindViewIgnoreCase(ANSITEXTVIEW("$locformat"));
			FCbFieldView LocNamespaceField = Object.FindViewIgnoreCase(ANSITEXTVIEW("$locns"));
			FCbFieldView LocKeyField = Object.FindViewIgnoreCase(ANSITEXTVIEW("$lockey"));
			if (LocFormatField.IsString() && LocNamespaceField.IsString() && LocKeyField.IsString())
			{
				TStringBuilder<32> Namespace(InPlace, LocNamespaceField.AsString());
				TStringBuilder<32> Key(InPlace, LocKeyField.AsString());
				TUtf8StringBuilder<128> Format(InPlace, LocFormatField.AsString());
				FInlineLogTemplate Template(*Namespace, *Key, *Format, {.bAllowSubObjectReferences = true});
				Template.FormatTo(Out, Object.CreateViewIterator());
				break;
			}

			// Write as JSON as a fallback.
			Out.AppendChar('{');
			bool bNeedsComma = false;
			for (FCbFieldView It : Field)
			{
				if (bNeedsComma)
				{
					Out.AppendChar(',').AppendChar(' ');
				}
				bNeedsComma = true;
				Serialization::Private::AppendQuotedJsonString(Out, It.GetName());
				Out.AppendChar(':').AppendChar(' ');
				LogJsonFieldValue(Out, It);
			}
			Out.AppendChar('}');
		}
		break;
	case ECbFieldType::Array:
	case ECbFieldType::UniformArray:
		{
			Out.AppendChar('[');
			bool bNeedsComma = false;
			for (FCbFieldView It : Field)
			{
				if (bNeedsComma)
				{
					Out.AppendChar(',').AppendChar(' ');
				}
				bNeedsComma = true;
				LogJsonFieldValue(Out, It);
			}
			Out.AppendChar(']');
		}
		break;
	case ECbFieldType::Binary:
		CompactBinaryToCompactJson(Field.RemoveName(), Out);
		break;
	case ECbFieldType::String:
		Out.Append(Accessor.AsString());
		break;
	case ECbFieldType::IntegerPositive:
		Out << Accessor.AsIntegerPositive();
		break;
	case ECbFieldType::IntegerNegative:
		Out << Accessor.AsIntegerNegative();
		break;
	case ECbFieldType::Float32:
	case ECbFieldType::Float64:
		CompactBinaryToCompactJson(Field.RemoveName(), Out);
		break;
	case ECbFieldType::BoolFalse:
		Out.Append(ANSITEXTVIEW("false"));
		break;
	case ECbFieldType::BoolTrue:
		Out.Append(ANSITEXTVIEW("true"));
		break;
	case ECbFieldType::ObjectAttachment:
	case ECbFieldType::BinaryAttachment:
		Out << Accessor.AsAttachment();
		break;
	case ECbFieldType::Hash:
		Out << Accessor.AsHash();
		break;
	case ECbFieldType::Uuid:
		Out << Accessor.AsUuid();
		break;
	case ECbFieldType::DateTime:
		Out << FDateTime(Accessor.AsDateTimeTicks()).ToIso8601();
		break;
	case ECbFieldType::TimeSpan:
	{
		const FTimespan Span(Accessor.AsTimeSpanTicks());
		if (Span.GetDays() == 0)
		{
			Out << Span.ToString(TEXT("%h:%m:%s.%n"));
		}
		else
		{
			Out << Span.ToString(TEXT("%d.%h:%m:%s.%n"));
		}
		break;
	}
	case ECbFieldType::ObjectId:
		Out << Accessor.AsObjectId();
		break;
	case ECbFieldType::CustomById:
	case ECbFieldType::CustomByName:
		CompactBinaryToCompactJson(Field.RemoveName(), Out);
		break;
	default:
		checkNoEntry();
		break;
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static constexpr FAsciiSet GSpecValidFieldName = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
static constexpr FAsciiSet GSpecTypeChars = "bBcdoxXaAeEfFgGs";
// Any printable ASCII character may be a fill character except the braces that delimit field references.
static constexpr FAsciiSet GSpecFillChars = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz|~";
static constexpr FAsciiSet GSpecAlignChars = "<>^";
static constexpr FAsciiSet GSpecSignChars = "+- ";
static constexpr int32 GMaxSpecWidthAndPrecision = 1024;

static inline constexpr FFormatSpec::EAlign GetSpecAlign(UTF8CHAR Char)
{
	switch (ANSICHAR(Char))
	{
	case '<': return FFormatSpec::EAlign::Left;
	case '>': return FFormatSpec::EAlign::Right;
	case '^': return FFormatSpec::EAlign::Center;
	default:  return FFormatSpec::EAlign::Default;
	}
}

static inline constexpr FFormatSpec::ESign GetSpecSign(UTF8CHAR Char)
{
	switch (ANSICHAR(Char))
	{
	case '+': return FFormatSpec::ESign::Plus;
	case '-': return FFormatSpec::ESign::Minus;
	case ' ': return FFormatSpec::ESign::Space;
	default:
		checkf(false, TEXT("Invalid sign character '%c'."), Char);
		return FFormatSpec::ESign::Space;
	}
}

int32 TryParseFormatSpec(const FUtf8StringView Format, FFormatSpec& OutSpec)
{
	OutSpec = {};

	const int32 Len = Format.Len();
	int32 Offset = 0;

	// Width must start with a non-zero digit; precision may be zero, so it allows a leading zero.
	const auto TryParseWidthOrPrecision = [Format, &Offset](int32& OutValue, const bool bAllowLeadingZero) -> bool
	{
		const int32 Len = Format.Len();
		if (Offset < Len && Format[Offset] >= (bAllowLeadingZero ? '0' : '1') && Format[Offset] <= '9')
		{
			int32 Value = 0;
			do
			{
				if (Value <= GMaxSpecWidthAndPrecision)
				{
					Value = Value * 10 + int32(Format[Offset] - '0');
				}
				++Offset;
			}
			while (Offset < Len && Format[Offset] >= '0' && Format[Offset] <= '9');
			OutValue = Value;
			return true;
		}
		return false;
	};

	bool bInvalid = false;
	const auto TryParseFieldRef = [Format, &Offset, &bInvalid](FUtf8StringView& OutRef) -> bool
	{
		const int32 Len = Format.Len();
		if (Offset < Len && Format[Offset] == '{')
		{
			const int32 RefStart = Offset + 1;
			int32 RefEnd = RefStart;
			while (RefEnd < Len && GSpecValidFieldName.Contains(Format[RefEnd]))
			{
				++RefEnd;
			}
			if (RefEnd == RefStart || RefEnd == Len || Format[RefEnd] != '}')
			{
				bInvalid = true;
				return false;
			}
			OutRef = Format.Mid(RefStart, RefEnd - RefStart);
			Offset = RefEnd + 1;
			return true;
		}
		return false;
	};

	// A fill character is only valid when followed by an align character.
	if (Offset + 1 < Len && GSpecAlignChars.Contains(Format[Offset + 1]) && GSpecFillChars.Contains(Format[Offset]))
	{
		OutSpec.Fill = ANSICHAR(Format[Offset]);
		OutSpec.Align = GetSpecAlign(Format[Offset + 1]);
		Offset += 2;
	}
	else if (Offset < Len && GSpecAlignChars.Contains(Format[Offset]))
	{
		OutSpec.Align = GetSpecAlign(Format[Offset]);
		++Offset;
	}

	if (Offset < Len && GSpecSignChars.Contains(Format[Offset]))
	{
		OutSpec.Sign = GetSpecSign(Format[Offset]);
		++Offset;
	}

	if (Offset < Len && Format[Offset] == '#')
	{
		OutSpec.bAlternate = true;
		++Offset;
	}

	if (Offset < Len && Format[Offset] == '0')
	{
		OutSpec.bZeroPad = true;
		++Offset;
	}

	OutSpec.bHasWidth =
		TryParseWidthOrPrecision(OutSpec.Width, /*bAllowLeadingZero*/ false) ||
		TryParseFieldRef(OutSpec.WidthRef);
	if (bInvalid)
	{
		return INDEX_NONE;
	}

	if (Offset < Len && Format[Offset] == '.')
	{
		++Offset;
		OutSpec.bHasPrecision =
			TryParseWidthOrPrecision(OutSpec.Precision, /*bAllowLeadingZero*/ true) ||
			TryParseFieldRef(OutSpec.PrecisionRef);
		if (bInvalid)
		{
			return INDEX_NONE;
		}
		// A '.' must be followed by digits or a nested field reference.
		if (!OutSpec.bHasPrecision)
		{
			return INDEX_NONE;
		}
	}

	// Locale flag. Requests invariant ',' digit grouping; see FFormatSpec::bLocale.
	if (Offset < Len && Format[Offset] == 'L')
	{
		OutSpec.bLocale = true;
		++Offset;
	}

	if (Offset < Len && GSpecTypeChars.Contains(Format[Offset]))
	{
		OutSpec.Type = ANSICHAR(Format[Offset]);
		++Offset;
	}

	if (Offset < Len && Format[Offset] == '}')
	{
		return Offset;
	}
	return INDEX_NONE;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** The unpadded value of a field plus the state that the padding step needs. */
struct FSpecPayload
{
	TUtf8StringBuilder<256> Text;
	/** Offset where zero-padding is inserted, after any sign and base prefix. */
	int32 ZeroPadOffset = 0;
	/** End of the integral digit run that locale grouping applies to. Start is ZeroPadOffset. */
	int32 IntegralEndOffset = 0;
	bool bNumeric = false;
	bool bAllowZeroPad = false;
	/** Insert invariant ',' separators into the integral digit run [ZeroPadOffset, IntegralEndOffset). */
	bool bGroupIntegral = false;
};

static int32 ResolveSpecSize(const FUtf8StringView Ref, const bool bHasStatic, const int32 StaticValue, const int32 DynamicValue)
{
	int32 Value = -1;
	if (!Ref.IsEmpty())
	{
		Value = DynamicValue;
	}
	else if (bHasStatic)
	{
		Value = StaticValue;
	}
	return Value < 0 ? -1 : FPlatformMath::Min(Value, GMaxSpecWidthAndPrecision);
}

static FUtf8StringView TruncateToCodePoints(const FUtf8StringView View, const int32 MaxCodePoints)
{
	int32 Count = 0;
	for (FUtf8Iterator It(View); It; ++It)
	{
		if (Count == MaxCodePoints)
		{
			return View.Left(int32(It.GetData() - View.GetData()));
		}
		++Count;
	}
	return View;
}

static void RenderIntegerWithSpec(FSpecPayload& Payload, const uint64 Magnitude, const bool bNegative, const FFormatSpec& Spec)
{
	ANSICHAR Type = Spec.Type;
	switch (Type)
	{
	case 'b':
	case 'B':
	case 'c':
	case 'd':
	case 'o':
	case 'x':
	case 'X':
		break;
	default:
		// Float and string presentation types do not apply to integers.
		Type = 0;
		break;
	}

	if (Type == 'c')
	{
		const bool bSurrogate = Magnitude >= 0xD800 && Magnitude <= 0xDFFF;
		if (!bNegative && Magnitude <= 0x10FFFF && !bSurrogate)
		{
			// Characters use left alignment by default and never zero-pad, matching std::format.
			Payload.Text.AppendChar(UTF32CHAR(Magnitude));
			return;
		}
		Type = 0;
	}

	if (bNegative)
	{
		Payload.Text.AppendChar(UTF8CHAR('-'));
	}
	else if (Spec.Sign == FFormatSpec::ESign::Plus)
	{
		Payload.Text.AppendChar(UTF8CHAR('+'));
	}
	else if (Spec.Sign == FFormatSpec::ESign::Space)
	{
		Payload.Text.AppendChar(UTF8CHAR(' '));
	}

	if (Spec.bAlternate)
	{
		switch (Type)
		{
		case 'b': Payload.Text.Append(ANSITEXTVIEW("0b")); break;
		case 'B': Payload.Text.Append(ANSITEXTVIEW("0B")); break;
		case 'x': Payload.Text.Append(ANSITEXTVIEW("0x")); break;
		case 'X': Payload.Text.Append(ANSITEXTVIEW("0X")); break;
		case 'o':
			// std::format omits the octal prefix for zero.
			if (Magnitude != 0)
			{
				Payload.Text.AppendChar(UTF8CHAR('0'));
			}
			break;
		default:
			break;
		}
	}

	Payload.bNumeric = true;
	Payload.bAllowZeroPad = true;
	Payload.ZeroPadOffset = Payload.Text.Len();

	switch (Type)
	{
	case 'b':
	case 'B':
		for (int32 BitIndex = Magnitude ? 63 - int32(FPlatformMath::CountLeadingZeros64(Magnitude)) : 0; BitIndex >= 0; --BitIndex)
		{
			Payload.Text.AppendChar(UTF8CHAR('0' + int32((Magnitude >> BitIndex) & 1)));
		}
		break;
	case 'o':
	case 'x':
	case 'X':
	{
		// Format directly with snprintf because GetVarArgs does not support octal conversions.
		const ANSICHAR DigitFormat[] = {'%', 'l', 'l', Type, '\0'};
		ANSICHAR Digits[32];
		const int32 DigitsLen = snprintf(Digits, sizeof(Digits), DigitFormat, Magnitude);
		if (DigitsLen > 0)
		{
			Payload.Text.Append(Digits, DigitsLen);
		}
		break;
	}
	default:
		Payload.Text << Magnitude;
		// Locale grouping applies only to the decimal presentation of integers.
		Payload.bGroupIntegral = Spec.bLocale;
		break;
	}

	if (Payload.bGroupIntegral)
	{
		// Integers have no fractional or exponent part, so the integral run extends to the end.
		Payload.IntegralEndOffset = Payload.Text.Len();
	}
}

static void RenderFloatWithSpec(FSpecPayload& Payload, const FCbFieldView& Field, const double Value, const FFormatSpec& Spec, const int32 Precision)
{
	ANSICHAR Type = Spec.Type;
	switch (Type)
	{
	case 'a':
	case 'A':
	case 'e':
	case 'E':
	case 'f':
	case 'F':
	case 'g':
	case 'G':
		break;
	default:
		// Integer and string presentation types do not apply to floats.
		Type = 0;
		break;
	}

	Payload.bNumeric = true;
	// std::format pads non-finite values with spaces instead of zeros.
	Payload.bAllowZeroPad = FPlatformMath::IsFinite(Value);

	if (Type == 0 && Precision < 0)
	{
		// Default formatting must match LogFieldValue exactly when only sign/fill/align/width apply.
		TUtf8StringBuilder<64> Default;
		LogFieldValue(Default, Field);
		if (Default.Len() == 0 || Default.GetData()[0] != '-')
		{
			if (Spec.Sign == FFormatSpec::ESign::Plus)
			{
				Payload.Text.AppendChar(UTF8CHAR('+'));
			}
			else if (Spec.Sign == FFormatSpec::ESign::Space)
			{
				Payload.Text.AppendChar(UTF8CHAR(' '));
			}
		}
		Payload.Text.Append(Default);
	}
	else
	{
		ANSICHAR PrintFormat[8];
		int32 PrintFormatLen = 0;
		PrintFormat[PrintFormatLen++] = '%';
		if (Spec.Sign == FFormatSpec::ESign::Plus)
		{
			PrintFormat[PrintFormatLen++] = '+';
		}
		else if (Spec.Sign == FFormatSpec::ESign::Space)
		{
			PrintFormat[PrintFormatLen++] = ' ';
		}
		if (Spec.bAlternate)
		{
			PrintFormat[PrintFormatLen++] = '#';
		}
		// Hex floats only take a precision when one was given; everything else defaults to 6.
		const bool bHexFloat = Type == 'a' || Type == 'A';
		const bool bUsePrecision = !bHexFloat || Precision >= 0;
		if (bUsePrecision)
		{
			PrintFormat[PrintFormatLen++] = '.';
			PrintFormat[PrintFormatLen++] = '*';
		}
		PrintFormat[PrintFormatLen++] = Type ? Type : 'g';
		PrintFormat[PrintFormatLen] = '\0';

		// Format directly with snprintf because the maximum clamped precision produces numbers that
		// exceed the per-conversion buffer used by GetVarArgs. The buffer covers the worst case of
		// a sign, 309 integral digits, a separator, and 1024 fractional digits.
		ANSICHAR Number[2048];
		const int32 NumberLen = bUsePrecision
			? snprintf(Number, sizeof(Number), PrintFormat, Precision >= 0 ? Precision : 6, Value)
			: snprintf(Number, sizeof(Number), PrintFormat, Value);
		if (NumberLen > 0)
		{
			Payload.Text.Append(Number, FPlatformMath::Min(NumberLen, int32(sizeof(Number)) - 1));
		}
	}

	const FUtf8StringView Text = Payload.Text.ToView();
	int32 ZeroPadOffset = 0;
	if (Text.Len() > 0 && (Text[0] == '-' || Text[0] == '+' || Text[0] == ' '))
	{
		++ZeroPadOffset;
	}
	if (Text.Len() >= ZeroPadOffset + 2 && Text[ZeroPadOffset] == '0' && (Text[ZeroPadOffset + 1] == 'x' || Text[ZeroPadOffset + 1] == 'X'))
	{
		ZeroPadOffset += 2;
	}
	Payload.ZeroPadOffset = ZeroPadOffset;

	// Locale grouping applies to the integral digits of finite values; the fractional part,
	// the exponent, and non-finite text such as "inf" are left untouched.
	if (Spec.bLocale && FPlatformMath::IsFinite(Value))
	{
		int32 IntegralEnd = ZeroPadOffset;
		while (IntegralEnd < Text.Len() && Text[IntegralEnd] >= '0' && Text[IntegralEnd] <= '9')
		{
			++IntegralEnd;
		}
		if (IntegralEnd > ZeroPadOffset)
		{
			Payload.bGroupIntegral = true;
			Payload.IntegralEndOffset = IntegralEnd;
		}
	}
}

static void AppendTextWithAlignment(FUtf8StringBuilderBase& Out, const FUtf8StringView Text, const FFormatSpec& Spec, const int32 PadCount, const bool bNumeric)
{
	FFormatSpec::EAlign Align = Spec.Align;
	if (Align == FFormatSpec::EAlign::Default)
	{
		Align = bNumeric ? FFormatSpec::EAlign::Right : FFormatSpec::EAlign::Left;
	}

	// Center puts the extra fill character on the right, matching std::format.
	int32 LeftPad = 0;
	if (Align == FFormatSpec::EAlign::Right)
	{
		LeftPad = PadCount;
	}
	else if (Align == FFormatSpec::EAlign::Center)
	{
		LeftPad = PadCount / 2;
	}

	for (int32 Index = 0; Index < LeftPad; ++Index)
	{
		Out.AppendChar(UTF8CHAR(Spec.Fill));
	}
	Out.Append(Text);
	for (int32 Index = LeftPad; Index < PadCount; ++Index)
	{
		Out.AppendChar(UTF8CHAR(Spec.Fill));
	}
}

// Emits a numeric value whose integral digit run is grouped with the invariant ',' separator. The
// prefix (sign and any base marker), integral digits, separators, and suffix (fraction and exponent)
// are all ASCII, so the field width measured in code points equals the byte length throughout.
static void AppendGroupedNumberWithPadding(FUtf8StringBuilderBase& Out, const FSpecPayload& Payload, const FFormatSpec& Spec, const int32 Width)
{
	const FUtf8StringView Text = Payload.Text.ToView();
	const FUtf8StringView Prefix = Text.Left(Payload.ZeroPadOffset);
	const int32 IntegralLen = Payload.IntegralEndOffset - Payload.ZeroPadOffset;
	const FUtf8StringView Digits = Text.Mid(Payload.ZeroPadOffset, IntegralLen);
	const FUtf8StringView Suffix = Text.RightChop(Payload.IntegralEndOffset);

	const auto FieldWidth = [&Prefix, &Suffix](const int32 DigitCount) -> int32
	{
		const int32 SeparatorCount = DigitCount > 0 ? (DigitCount - 1) / 3 : 0;
		return Prefix.Len() + DigitCount + SeparatorCount + Suffix.Len();
	};

	// Zero-padding fills the integral run with leading zeros that also participate in grouping. The
	// separators count toward the field width, so widen one digit at a time until the width is met.
	int32 DigitCount = IntegralLen;
	const bool bZeroFill = Spec.bZeroPad && Spec.Align == FFormatSpec::EAlign::Default && Payload.bAllowZeroPad && Width >= 0;
	if (bZeroFill)
	{
		while (FieldWidth(DigitCount) < Width)
		{
			++DigitCount;
		}
	}

	TUtf8StringBuilder<288> Grouped;
	Grouped.Append(Prefix);
	const int32 LeadingZeros = DigitCount - IntegralLen;
	for (int32 Index = 0; Index < DigitCount; ++Index)
	{
		if (Index > 0 && (DigitCount - Index) % 3 == 0)
		{
			Grouped.AppendChar(UTF8CHAR(','));
		}
		Grouped.AppendChar(Index < LeadingZeros ? UTF8CHAR('0') : Digits[Index - LeadingZeros]);
	}
	Grouped.Append(Suffix);

	const FUtf8StringView GroupedText = Grouped.ToView();
	const int32 PadCount = Width >= 0 ? Width - GroupedText.Len() : 0;
	if (PadCount <= 0)
	{
		Out.Append(GroupedText);
		return;
	}
	// Any width beyond the grouped value (e.g. an explicit alignment that disabled zero-fill) uses fill.
	AppendTextWithAlignment(Out, GroupedText, Spec, PadCount, /*bNumeric*/ true);
}

static void AppendPayloadWithPadding(FUtf8StringBuilderBase& Out, const FSpecPayload& Payload, const FFormatSpec& Spec, const int32 Width)
{
	if (Payload.bGroupIntegral && Payload.IntegralEndOffset > Payload.ZeroPadOffset)
	{
		AppendGroupedNumberWithPadding(Out, Payload, Spec, Width);
		return;
	}

	const FUtf8StringView Text = Payload.Text.ToView();
	int32 PadCount = 0;
	if (Width >= 0)
	{
		int32 CodePointCount = 0;
		for (FUtf8Iterator It(Text); It; ++It)
		{
			++CodePointCount;
		}
		PadCount = Width - CodePointCount;
	}
	if (PadCount <= 0)
	{
		Out.Append(Text);
		return;
	}

	// An explicit alignment disables zero-padding, matching std::format.
	if (Spec.bZeroPad && Spec.Align == FFormatSpec::EAlign::Default && Payload.bNumeric && Payload.bAllowZeroPad)
	{
		Out.Append(Text.Left(Payload.ZeroPadOffset));
		for (int32 Index = 0; Index < PadCount; ++Index)
		{
			Out.AppendChar(UTF8CHAR('0'));
		}
		Out.Append(Text.RightChop(Payload.ZeroPadOffset));
		return;
	}

	AppendTextWithAlignment(Out, Text, Spec, PadCount, Payload.bNumeric);
}

void FormatFieldValueWithSpec(FUtf8StringBuilderBase& Out, const FCbFieldView& Field, const FFormatSpec& Spec, const int32 DynamicWidth, const int32 DynamicPrecision)
{
	const int32 Width = ResolveSpecSize(Spec.WidthRef, Spec.bHasWidth, Spec.Width, DynamicWidth);
	const int32 Precision = ResolveSpecSize(Spec.PrecisionRef, Spec.bHasPrecision, Spec.Precision, DynamicPrecision);

	FSpecPayload Payload;

	switch (FCbValue Accessor = Field.GetValue(); Accessor.GetType())
	{
	case ECbFieldType::IntegerPositive:
		RenderIntegerWithSpec(Payload, Accessor.AsIntegerPositive(), /*bNegative*/ false, Spec);
		break;
	case ECbFieldType::IntegerNegative:
	{
		const int64 Value = Accessor.AsIntegerNegative();
		RenderIntegerWithSpec(Payload, ~uint64(Value) + 1, /*bNegative*/ true, Spec);
		break;
	}
	case ECbFieldType::Float32:
		RenderFloatWithSpec(Payload, Field, Accessor.AsFloat32(), Spec, Precision);
		break;
	case ECbFieldType::Float64:
		RenderFloatWithSpec(Payload, Field, Accessor.AsFloat64(), Spec, Precision);
		break;
	case ECbFieldType::String:
	{
		const FUtf8StringView Value = Accessor.AsString();
		Payload.Text.Append(Precision >= 0 ? TruncateToCodePoints(Value, Precision) : Value);
		break;
	}
	case ECbFieldType::BoolFalse:
	case ECbFieldType::BoolTrue:
		switch (Spec.Type)
		{
		case 'b':
		case 'B':
		case 'c':
		case 'd':
		case 'o':
		case 'x':
		case 'X':
			RenderIntegerWithSpec(Payload, Accessor.AsBool() ? 1 : 0, /*bNegative*/ false, Spec);
			break;
		default:
			Payload.Text.Append(Accessor.AsBool() ? ANSITEXTVIEW("true") : ANSITEXTVIEW("false"));
			break;
		}
		break;
	default:
		LogFieldValue(Payload.Text, Field);
		break;
	}

	AppendPayloadWithPadding(Out, Payload, Spec, Width);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void RewriteFormatWithoutSpecs(
	FUtf8StringBuilderBase& Out,
	const FUtf8StringView Format,
	const ELogFormatDialect Dialect,
	const TFunctionRef<void(FUtf8StringView FieldPath, const FFormatSpec* SpecOrNull)> OnField)
{
	const int32 Len = Format.Len();
	int32 CopyStart = 0;
	int32 Offset = 0;
	while (Offset < Len)
	{
		const UTF8CHAR Char = Format[Offset];

		if (Dialect == ELogFormatDialect::Localized && Char == '`')
		{
			const bool bEscape = Offset + 1 < Len &&
				(Format[Offset + 1] == '`' || Format[Offset + 1] == '{' || Format[Offset + 1] == '}');
			Offset += bEscape ? 2 : 1;
			continue;
		}

		// '}' and '}}' are plain text and copy through unchanged.
		if (Char != '{')
		{
			++Offset;
			continue;
		}

		if (Dialect == ELogFormatDialect::Standard && Offset + 1 < Len && Format[Offset + 1] == '{')
		{
			Offset += 2;
			continue;
		}

		const int32 PathStart = Offset + 1;
		int32 PathEnd = PathStart;
		while (PathEnd < Len && GSpecValidFieldName.Contains(Format[PathEnd]))
		{
			++PathEnd;
		}
		const FUtf8StringView FieldPath = Format.Mid(PathStart, PathEnd - PathStart);

		if (!FieldPath.IsEmpty() && PathEnd < Len && Format[PathEnd] == '}')
		{
			OnField(FieldPath, nullptr);
			Offset = PathEnd + 1;
			continue;
		}

		if (!FieldPath.IsEmpty() && PathEnd < Len && Format[PathEnd] == ':')
		{
			FFormatSpec Spec;
			const int32 CloseOffset = TryParseFormatSpec(Format.RightChop(PathEnd + 1), Spec);
			if (CloseOffset != INDEX_NONE)
			{
				Out.Append(Format.Mid(CopyStart, PathEnd - CopyStart));
				Out.AppendChar(UTF8CHAR('}'));
				OnField(FieldPath, &Spec);
				Offset = PathEnd + 1 + CloseOffset + 1;
				CopyStart = Offset;
				continue;
			}
		}

		// Malformed field reference. Copy through unchanged and resume scanning after the '{'.
		++Offset;
	}

	Out.Append(Format.Mid(CopyStart, Len - CopyStart));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool TryMapSpecToNumberFormatting(
	const FFormatSpec& Spec,
	const ECbFieldType FieldType,
	const int32 DynamicWidth,
	const int32 DynamicPrecision,
	FNumberFormattingOptions& OutOptions,
	bool& bOutIsNoOp)
{
	bOutIsNoOp = false;

	const ECbFieldType Type = FCbFieldType::GetType(FieldType);
	const bool bInteger = Type == ECbFieldType::IntegerPositive || Type == ECbFieldType::IntegerNegative;
	const bool bFloat = Type == ECbFieldType::Float32 || Type == ECbFieldType::Float64;
	if (!bInteger && !bFloat)
	{
		return false;
	}

	if (Spec.bAlternate || Spec.Sign == FFormatSpec::ESign::Space || Spec.Align != FFormatSpec::EAlign::Default)
	{
		return false;
	}

	int32 Width = -1;
	if (!Spec.WidthRef.IsEmpty())
	{
		if (DynamicWidth < 0)
		{
			return false;
		}
		Width = FPlatformMath::Min(DynamicWidth, GMaxSpecWidthAndPrecision);
	}
	else if (Spec.bHasWidth)
	{
		Width = FPlatformMath::Min(Spec.Width, GMaxSpecWidthAndPrecision);
	}

	int32 Precision = -1;
	if (!Spec.PrecisionRef.IsEmpty())
	{
		if (DynamicPrecision < 0)
		{
			return false;
		}
		Precision = FPlatformMath::Min(DynamicPrecision, GMaxSpecWidthAndPrecision);
	}
	else if (Spec.bHasPrecision)
	{
		Precision = FPlatformMath::Min(Spec.Precision, GMaxSpecWidthAndPrecision);
	}

	bool bMapped = false;

	if (bInteger)
	{
		if ((Spec.Type != 0 && Spec.Type != 'd') || Precision >= 0)
		{
			return false;
		}
		if (Width >= 0)
		{
			// Only zero-padded width maps; plain width needs space padding that AsNumber cannot do.
			if (!Spec.bZeroPad)
			{
				return false;
			}
			OutOptions.SetMinimumIntegralDigits(Width);
			OutOptions.SetUseGrouping(false);
			bMapped = true;
		}
		else if (Spec.bZeroPad)
		{
			return false;
		}
	}
	else
	{
		if (Spec.Type != 0 && Spec.Type != 'f' && Spec.Type != 'F')
		{
			return false;
		}
		if (Width >= 0 || Spec.bZeroPad)
		{
			return false;
		}
		if (Spec.Type != 0)
		{
			const int32 FractionalDigits = Precision >= 0 ? Precision : 6;
			OutOptions.SetMinimumFractionalDigits(FractionalDigits);
			OutOptions.SetMaximumFractionalDigits(FractionalDigits);
			bMapped = true;
		}
		else if (Precision >= 0)
		{
			OutOptions.SetMinimumFractionalDigits(0);
			OutOptions.SetMaximumFractionalDigits(Precision);
			bMapped = true;
		}
	}

	if (Spec.Sign == FFormatSpec::ESign::Plus)
	{
		OutOptions.SetAlwaysSign(true);
		bMapped = true;
	}

	bOutIsNoOp = !bMapped;
	return true;
}

} // UE::Logging::Private
