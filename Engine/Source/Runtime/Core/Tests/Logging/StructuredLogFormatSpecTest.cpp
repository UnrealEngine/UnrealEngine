// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/StructuredLogFormatSpec.h"

#if WITH_TESTS

#include "Internationalization/Text.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Tests/TestHarnessAdapter.h"

#include <limits>

namespace UE::Logging::Private
{

TEST_CASE_NAMED(FStructuredLogFormatSpecTest, "Core::Logging::StructuredLogFormatSpec", "[Core][SmokeFilter]")
{
	const FIoHash Hash = FIoHash::HashBuffer(MakeMemoryView(ANSITEXTVIEW("Hash")));
	const FGuid Uuid = FGuid::NewGuidFromHash(FBlake3::HashBuffer(MakeMemoryView(ANSITEXTVIEW("Guid"))));
	const FDateTime DateTime(2025, 4, 10, 11, 15, 30, 123);

	const auto MakeFields = [&]
	{
		TCbWriter<1024> Fields;
		Fields.AddInteger(ANSITEXTVIEW("Int"), 63);
		Fields.AddInteger(ANSITEXTVIEW("Neg"), -64);
		Fields.AddInteger(ANSITEXTVIEW("Zero"), 0);
		Fields.AddInteger(ANSITEXTVIEW("CharA"), 65);
		Fields.AddInteger(ANSITEXTVIEW("CharEmoji"), 0x1F600);
		Fields.AddInteger(ANSITEXTVIEW("CharSurrogate"), 0xD800);
		Fields.AddInteger(ANSITEXTVIEW("CharOutOfRange"), 0x110000);
		Fields.AddInteger(ANSITEXTVIEW("Grouped"), 1234567);
		Fields.AddInteger(ANSITEXTVIEW("NegGrouped"), -1234567);
		Fields.AddInteger(ANSITEXTVIEW("Thousand"), 1000);
		Fields.AddFloat(ANSITEXTVIEW("Double"), 123.456);
		Fields.AddFloat(ANSITEXTVIEW("NegDouble"), -123.456);
		Fields.AddFloat(ANSITEXTVIEW("Half"), 0.5);
		Fields.AddFloat(ANSITEXTVIEW("OnePointFive"), 1.5);
		Fields.AddFloat(ANSITEXTVIEW("GroupedFloat"), 1234567.5);
		Fields.AddFloat(ANSITEXTVIEW("NaN"), std::numeric_limits<double>::quiet_NaN());
		Fields.AddFloat(ANSITEXTVIEW("Inf"), std::numeric_limits<double>::infinity());
		Fields.AddString(ANSITEXTVIEW("Str"), UTF8TEXTVIEW("h\u00E9llo"));
		Fields.AddString(ANSITEXTVIEW("StrEmoji"), UTF8TEXTVIEW("a\U0001F600b"));
		Fields.AddBool(ANSITEXTVIEW("True"), true);
		Fields.AddBool(ANSITEXTVIEW("False"), false);
		Fields.AddNull(ANSITEXTVIEW("Null"));
		Fields.AddHash(ANSITEXTVIEW("Hash"), Hash);
		Fields.AddUuid(ANSITEXTVIEW("Uuid"), Uuid);
		Fields.AddDateTime(ANSITEXTVIEW("DateTime"), DateTime);
		Fields.BeginObject(ANSITEXTVIEW("Object"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.EndObject();
		Fields.BeginArray(ANSITEXTVIEW("Array"));
		Fields.AddInteger(1);
		Fields.AddInteger(2);
		Fields.AddInteger(3);
		Fields.EndArray();
		return Fields.Save();
	};

	const FCbFieldIterator Fields = MakeFields();

	const auto FindField = [&Fields](FUtf8StringView Name) -> FCbFieldView
	{
		for (FCbFieldIterator It = Fields; It; ++It)
		{
			if (It.GetName().Equals(Name))
			{
				return It;
			}
		}
		return FCbFieldView();
	};

	// Every parse helper writes the format into this builder so that the WidthRef/PrecisionRef
	// views in the parsed spec remain valid until the next parse.
	TUtf8StringBuilder<64> SpecFormat;

	// Parses a format like "{N:spec}" by passing the specifier text after the ':' at offset 2, and
	// returns the offset of '}' within that text.
	const auto ParseSpec = [&SpecFormat](FAnsiStringView FormatText, FFormatSpec& OutSpec) -> int32
	{
		SpecFormat.Reset();
		SpecFormat << FormatText;
		return TryParseFormatSpec(SpecFormat.ToView().RightChop(3), OutSpec);
	};

	const auto ParsesTo = [&ParseSpec, &SpecFormat](FAnsiStringView FormatText, FFormatSpec& OutSpec) -> bool
	{
		const int32 CloseOffset = ParseSpec(FormatText, OutSpec);
		// The '}' is the last character of the specifier text, which begins after the "{N:" prefix.
		return CloseOffset == SpecFormat.Len() - 1 - 3;
	};

	const auto Rejects = [&ParseSpec](FAnsiStringView FormatText) -> bool
	{
		FFormatSpec Spec;
		return ParseSpec(FormatText, Spec) == INDEX_NONE;
	};

	// Parses "{F" + SpecText + "}" and formats Field with it to UTF-8 output.
	const auto TestSpec = [&SpecFormat](
		const FCbFieldView& Field,
		FAnsiStringView SpecText,
		FUtf8StringView Expected,
		int32 DynamicWidth = -1,
		int32 DynamicPrecision = -1)
	{
		SpecFormat.Reset();
		SpecFormat << "{F" << SpecText << "}";
		FFormatSpec Spec;
		// Parse the specifier text after the ':' at offset 2; its '}' is the final character.
		const int32 CloseOffset = TryParseFormatSpec(SpecFormat.ToView().RightChop(3), Spec);
		CHECK(CloseOffset == SpecFormat.Len() - 1 - 3);
		if (CloseOffset == INDEX_NONE)
		{
			return;
		}
		TUtf8StringBuilder<256> Message;
		FormatFieldValueWithSpec(Message, Field, Spec, DynamicWidth, DynamicPrecision);
		CHECK(Message.ToView().Equals(Expected));
	};

	SECTION("TryParseFormatSpec Accepts")
	{
		FFormatSpec Spec;

		// Empty specifier.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:}"), Spec));
		CHECK(Spec.Fill == ' ');
		CHECK(Spec.Type == 0);
		CHECK(Spec.Align == FFormatSpec::EAlign::Default);
		CHECK(Spec.Sign == FFormatSpec::ESign::Minus);
		CHECK_FALSE(Spec.bAlternate);
		CHECK_FALSE(Spec.bZeroPad);
		CHECK_FALSE(Spec.bHasWidth);
		CHECK_FALSE(Spec.bHasPrecision);
		CHECK_FALSE(Spec.bLocale);
		CHECK(Spec.WidthRef.IsEmpty());
		CHECK(Spec.PrecisionRef.IsEmpty());

		// Lone alignment.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:<}"), Spec));
		CHECK(Spec.Align == FFormatSpec::EAlign::Left);
		CHECK(Spec.Fill == ' ');
		CHECK(ParsesTo(ANSITEXTVIEW("{N:>}"), Spec));
		CHECK(Spec.Align == FFormatSpec::EAlign::Right);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:^}"), Spec));
		CHECK(Spec.Align == FFormatSpec::EAlign::Center);

		// Fill with alignment, including fill characters that look like other grammar elements.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:*^}"), Spec));
		CHECK(Spec.Fill == '*');
		CHECK(Spec.Align == FFormatSpec::EAlign::Center);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:0<}"), Spec));
		CHECK(Spec.Fill == '0');
		CHECK(Spec.Align == FFormatSpec::EAlign::Left);
		CHECK_FALSE(Spec.bZeroPad);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:<<}"), Spec));
		CHECK(Spec.Fill == '<');
		CHECK(Spec.Align == FFormatSpec::EAlign::Left);
		CHECK(ParsesTo(ANSITEXTVIEW("{N: ^}"), Spec));
		CHECK(Spec.Fill == ' ');
		CHECK(Spec.Align == FFormatSpec::EAlign::Center);

		// Signs.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:+}"), Spec));
		CHECK(Spec.Sign == FFormatSpec::ESign::Plus);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:-}"), Spec));
		CHECK(Spec.Sign == FFormatSpec::ESign::Minus);
		CHECK(ParsesTo(ANSITEXTVIEW("{N: }"), Spec));
		CHECK(Spec.Sign == FFormatSpec::ESign::Space);

		// Sign, alternate, and zero-pad combinations.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:#}"), Spec));
		CHECK(Spec.bAlternate);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:0}"), Spec));
		CHECK(Spec.bZeroPad);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:+#}"), Spec));
		CHECK((Spec.Sign == FFormatSpec::ESign::Plus && Spec.bAlternate && !Spec.bZeroPad));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:+0}"), Spec));
		CHECK((Spec.Sign == FFormatSpec::ESign::Plus && !Spec.bAlternate && Spec.bZeroPad));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:#0}"), Spec));
		CHECK((Spec.bAlternate && Spec.bZeroPad));
		CHECK(ParsesTo(ANSITEXTVIEW("{N: #0}"), Spec));
		CHECK((Spec.Sign == FFormatSpec::ESign::Space && Spec.bAlternate && Spec.bZeroPad));

		// Static width and precision.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:10}"), Spec));
		CHECK((Spec.bHasWidth && Spec.Width == 10 && Spec.WidthRef.IsEmpty()));
		CHECK_FALSE(Spec.bHasPrecision);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:01}"), Spec));
		CHECK((Spec.bZeroPad && Spec.bHasWidth && Spec.Width == 1));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:.5}"), Spec));
		CHECK((Spec.bHasPrecision && Spec.Precision == 5 && Spec.PrecisionRef.IsEmpty()));
		CHECK_FALSE(Spec.bHasWidth);
		CHECK(ParsesTo(ANSITEXTVIEW("{N:.0}"), Spec));
		CHECK((Spec.bHasPrecision && Spec.Precision == 0));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:1024.1024}"), Spec));
		CHECK((Spec.Width == 1024 && Spec.Precision == 1024));

		// Dynamic width and precision references.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:{W}}"), Spec));
		CHECK(Spec.bHasWidth);
		CHECK(Spec.WidthRef.Equals(UTF8TEXTVIEW("W")));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:.{P}}"), Spec));
		CHECK(Spec.bHasPrecision);
		CHECK(Spec.PrecisionRef.Equals(UTF8TEXTVIEW("P")));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:{W}.{P}f}"), Spec));
		CHECK(Spec.WidthRef.Equals(UTF8TEXTVIEW("W")));
		CHECK(Spec.PrecisionRef.Equals(UTF8TEXTVIEW("P")));
		CHECK(Spec.Type == 'f');
		CHECK(ParsesTo(ANSITEXTVIEW("{N:{W}.5}"), Spec));
		CHECK((Spec.WidthRef.Equals(UTF8TEXTVIEW("W")) && Spec.Precision == 5));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:10.{P}}"), Spec));
		CHECK((Spec.Width == 10 && Spec.PrecisionRef.Equals(UTF8TEXTVIEW("P"))));

		// Every grammar element together.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:*<+#012.10Lf}"), Spec));
		CHECK(Spec.Fill == '*');
		CHECK(Spec.Align == FFormatSpec::EAlign::Left);
		CHECK(Spec.Sign == FFormatSpec::ESign::Plus);
		CHECK(Spec.bAlternate);
		CHECK(Spec.bZeroPad);
		CHECK((Spec.bHasWidth && Spec.Width == 12));
		CHECK((Spec.bHasPrecision && Spec.Precision == 10));
		CHECK(Spec.bLocale);
		CHECK(Spec.Type == 'f');

		// The locale flag parses after precision and before the type, with or without a type.
		CHECK(ParsesTo(ANSITEXTVIEW("{N:L}"), Spec));
		CHECK((Spec.bLocale && Spec.Type == 0));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:Ld}"), Spec));
		CHECK((Spec.bLocale && Spec.Type == 'd'));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:.2Lf}"), Spec));
		CHECK((Spec.bLocale && Spec.Precision == 2 && Spec.Type == 'f'));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:10Lx}"), Spec));
		CHECK((Spec.bLocale && Spec.Width == 10 && Spec.Type == 'x'));
		CHECK(ParsesTo(ANSITEXTVIEW("{N:{W}.{P}Lf}"), Spec));
		CHECK((Spec.bLocale && Spec.WidthRef.Equals(UTF8TEXTVIEW("W")) && Spec.PrecisionRef.Equals(UTF8TEXTVIEW("P")) && Spec.Type == 'f'));

		// Every presentation type.
		for (const ANSICHAR Type : ANSITEXTVIEW("bBcdoxXaAeEfFgGs"))
		{
			TUtf8StringBuilder<8> TypeFormat;
			TypeFormat << "{N:" << Type << "}";
			FFormatSpec TypeSpec;
			// The specifier "<type>}" begins after the "{N:" prefix, so '}' is at offset 1.
			CHECK(TryParseFormatSpec(TypeFormat.ToView().RightChop(3), TypeSpec) == 1);
			CHECK(TypeSpec.Type == Type);
		}
	}

	SECTION("TryParseFormatSpec Rejects")
	{
		// Unterminated.
		CHECK(Rejects(ANSITEXTVIEW("{N:")));
		CHECK(Rejects(ANSITEXTVIEW("{N:5")));
		CHECK(Rejects(ANSITEXTVIEW("{N:{W}d")));

		// Invalid fill characters.
		CHECK(Rejects(ANSITEXTVIEW("{N:\t<5}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:{<5}")));

		// Unknown presentation types.
		CHECK(Rejects(ANSITEXTVIEW("{N:q}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:5z}")));

		// The locale flag must precede the type: a trailing 'L' or a second 'L' is rejected.
		CHECK(Rejects(ANSITEXTVIEW("{N:fL}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:LL}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:Lq}")));

		// Width with a leading zero and a missing precision.
		CHECK(Rejects(ANSITEXTVIEW("{N:00}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:.}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:.x}")));

		// Nested references that are empty or carry their own specifier.
		CHECK(Rejects(ANSITEXTVIEW("{N:{}}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:{W:5}}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:.{P:d}}")));

		// Width and precision references are plain field names, not paths or array indices.
		CHECK(Rejects(ANSITEXTVIEW("{N:{Obj/X}}")));
		CHECK(Rejects(ANSITEXTVIEW("{N:.{Arr[0]}}")));
	}

	SECTION("FormatFieldValueWithSpec Integers")
	{
		const FCbFieldView Int = FindField(UTF8TEXTVIEW("Int"));
		const FCbFieldView Neg = FindField(UTF8TEXTVIEW("Neg"));
		const FCbFieldView Zero = FindField(UTF8TEXTVIEW("Zero"));

		TestSpec(Int, ANSITEXTVIEW(":d"), ANSITEXTVIEW("63"));
		TestSpec(Int, ANSITEXTVIEW(":b"), ANSITEXTVIEW("111111"));
		TestSpec(Int, ANSITEXTVIEW(":B"), ANSITEXTVIEW("111111"));
		TestSpec(Int, ANSITEXTVIEW(":o"), ANSITEXTVIEW("77"));
		TestSpec(Int, ANSITEXTVIEW(":x"), ANSITEXTVIEW("3f"));
		TestSpec(Int, ANSITEXTVIEW(":X"), ANSITEXTVIEW("3F"));

		// Alternate form prefixes.
		TestSpec(Int, ANSITEXTVIEW(":#b"), ANSITEXTVIEW("0b111111"));
		TestSpec(Int, ANSITEXTVIEW(":#B"), ANSITEXTVIEW("0B111111"));
		TestSpec(Int, ANSITEXTVIEW(":#o"), ANSITEXTVIEW("077"));
		TestSpec(Int, ANSITEXTVIEW(":#x"), ANSITEXTVIEW("0x3f"));
		TestSpec(Int, ANSITEXTVIEW(":#X"), ANSITEXTVIEW("0X3F"));
		TestSpec(Zero, ANSITEXTVIEW(":#o"), ANSITEXTVIEW("0"));
		TestSpec(Zero, ANSITEXTVIEW(":#x"), ANSITEXTVIEW("0x0"));

		// Signs.
		TestSpec(Int, ANSITEXTVIEW(":+d"), ANSITEXTVIEW("+63"));
		TestSpec(Int, ANSITEXTVIEW(": d"), ANSITEXTVIEW(" 63"));
		TestSpec(Int, ANSITEXTVIEW(":-d"), ANSITEXTVIEW("63"));
		TestSpec(Neg, ANSITEXTVIEW(":+d"), ANSITEXTVIEW("-64"));
		TestSpec(Neg, ANSITEXTVIEW(":x"), ANSITEXTVIEW("-40"));
		TestSpec(Neg, ANSITEXTVIEW(":#x"), ANSITEXTVIEW("-0x40"));

		// Zero-padding pads after the sign and base prefix, and an explicit alignment disables it.
		TestSpec(Int, ANSITEXTVIEW(":#06x"), ANSITEXTVIEW("0x003f"));
		TestSpec(Int, ANSITEXTVIEW(":#08x"), ANSITEXTVIEW("0x00003f"));
		TestSpec(Neg, ANSITEXTVIEW(":05d"), ANSITEXTVIEW("-0064"));
		TestSpec(Int, ANSITEXTVIEW(":>05d"), ANSITEXTVIEW("   63"));

		// The 'c' type writes a code point and falls back to decimal when out of range.
		TestSpec(FindField(UTF8TEXTVIEW("CharA")), ANSITEXTVIEW(":c"), ANSITEXTVIEW("A"));
		TestSpec(FindField(UTF8TEXTVIEW("CharEmoji")), ANSITEXTVIEW(":c"), UTF8TEXTVIEW("\U0001F600"));
		TestSpec(FindField(UTF8TEXTVIEW("CharSurrogate")), ANSITEXTVIEW(":c"), ANSITEXTVIEW("55296"));
		TestSpec(FindField(UTF8TEXTVIEW("CharOutOfRange")), ANSITEXTVIEW(":c"), ANSITEXTVIEW("1114112"));
		TestSpec(Neg, ANSITEXTVIEW(":c"), ANSITEXTVIEW("-64"));
		TestSpec(FindField(UTF8TEXTVIEW("CharA")), ANSITEXTVIEW(":3c"), ANSITEXTVIEW("A  "));

		// Float and string types do not apply to integers; everything else still applies.
		TestSpec(Int, ANSITEXTVIEW(":f"), ANSITEXTVIEW("63"));
		TestSpec(Int, ANSITEXTVIEW(":.2f"), ANSITEXTVIEW("63"));
		TestSpec(Int, ANSITEXTVIEW(":s"), ANSITEXTVIEW("63"));
		TestSpec(Int, ANSITEXTVIEW(":+05e"), ANSITEXTVIEW("+0063"));
	}

	SECTION("FormatFieldValueWithSpec Floats")
	{
		const FCbFieldView Double = FindField(UTF8TEXTVIEW("Double"));
		const FCbFieldView NegDouble = FindField(UTF8TEXTVIEW("NegDouble"));
		const FCbFieldView OnePointFive = FindField(UTF8TEXTVIEW("OnePointFive"));
		const FCbFieldView NaN = FindField(UTF8TEXTVIEW("NaN"));
		const FCbFieldView Inf = FindField(UTF8TEXTVIEW("Inf"));

		TestSpec(Double, ANSITEXTVIEW(":f"), ANSITEXTVIEW("123.456000"));
		TestSpec(Double, ANSITEXTVIEW(":F"), ANSITEXTVIEW("123.456000"));
		TestSpec(Double, ANSITEXTVIEW(":.1f"), ANSITEXTVIEW("123.5"));
		TestSpec(Double, ANSITEXTVIEW(":.0f"), ANSITEXTVIEW("123"));
		TestSpec(Double, ANSITEXTVIEW(":e"), ANSITEXTVIEW("1.234560e+02"));
		TestSpec(Double, ANSITEXTVIEW(":E"), ANSITEXTVIEW("1.234560E+02"));
		TestSpec(Double, ANSITEXTVIEW(":g"), ANSITEXTVIEW("123.456"));
		TestSpec(Double, ANSITEXTVIEW(":G"), ANSITEXTVIEW("123.456"));
		TestSpec(Double, ANSITEXTVIEW(":.2g"), ANSITEXTVIEW("1.2e+02"));
		TestSpec(OnePointFive, ANSITEXTVIEW(":.3a"), ANSITEXTVIEW("0x1.800p+0"));
		TestSpec(OnePointFive, ANSITEXTVIEW(":.3A"), ANSITEXTVIEW("0X1.800P+0"));

		// No type with a precision formats as general; without one it matches default formatting.
		TestSpec(Double, ANSITEXTVIEW(":.4"), ANSITEXTVIEW("123.5"));
		TestSpec(Double, ANSITEXTVIEW(":"), ANSITEXTVIEW("123.456"));
		TestSpec(Double, ANSITEXTVIEW(":+"), ANSITEXTVIEW("+123.456"));
		TestSpec(NegDouble, ANSITEXTVIEW(":+"), ANSITEXTVIEW("-123.456"));
		TestSpec(Double, ANSITEXTVIEW(":12"), ANSITEXTVIEW("     123.456"));

		// Zero-padding pads after the sign and the hex float prefix.
		TestSpec(Double, ANSITEXTVIEW(":012f"), ANSITEXTVIEW("00123.456000"));
		TestSpec(NegDouble, ANSITEXTVIEW(":010.1f"), ANSITEXTVIEW("-0000123.5"));
		TestSpec(OnePointFive, ANSITEXTVIEW(":012.3a"), ANSITEXTVIEW("0x001.800p+0"));

		// Non-finite values never zero-pad.
		TestSpec(NaN, ANSITEXTVIEW(":08.1f"), ANSITEXTVIEW("     nan"));
		TestSpec(Inf, ANSITEXTVIEW(":08f"), ANSITEXTVIEW("     inf"));
		TestSpec(Inf, ANSITEXTVIEW(":+f"), ANSITEXTVIEW("+inf"));

		// Integer types do not apply to floats.
		TestSpec(Double, ANSITEXTVIEW(":d"), ANSITEXTVIEW("123.456"));
		TestSpec(Double, ANSITEXTVIEW(":#x"), ANSITEXTVIEW("123.456"));
	}

	SECTION("FormatFieldValueWithSpec Strings")
	{
		const FCbFieldView Str = FindField(UTF8TEXTVIEW("Str"));
		const FCbFieldView StrEmoji = FindField(UTF8TEXTVIEW("StrEmoji"));

		// Precision truncates to a count of code points, not bytes.
		TestSpec(Str, ANSITEXTVIEW(":.3"), UTF8TEXTVIEW("h\u00E9l"));
		TestSpec(Str, ANSITEXTVIEW(":.3s"), UTF8TEXTVIEW("h\u00E9l"));
		TestSpec(Str, ANSITEXTVIEW(":.0"), UTF8TEXTVIEW(""));
		TestSpec(Str, ANSITEXTVIEW(":.10"), UTF8TEXTVIEW("h\u00E9llo"));
		TestSpec(StrEmoji, ANSITEXTVIEW(":.2"), UTF8TEXTVIEW("a\U0001F600"));

		// Width counts code points and strings align left by default.
		TestSpec(Str, ANSITEXTVIEW(":>8"), UTF8TEXTVIEW("   h\u00E9llo"));
		TestSpec(Str, ANSITEXTVIEW(":7"), UTF8TEXTVIEW("h\u00E9llo  "));
		TestSpec(Str, ANSITEXTVIEW(":*^9"), UTF8TEXTVIEW("**h\u00E9llo**"));
		TestSpec(StrEmoji, ANSITEXTVIEW(":>5"), UTF8TEXTVIEW("  a\U0001F600b"));

		// Numeric types and zero-padding do not apply to strings.
		TestSpec(Str, ANSITEXTVIEW(":d"), UTF8TEXTVIEW("h\u00E9llo"));
		TestSpec(Str, ANSITEXTVIEW(":08"), UTF8TEXTVIEW("h\u00E9llo   "));
	}

	SECTION("FormatFieldValueWithSpec Bools")
	{
		const FCbFieldView True = FindField(UTF8TEXTVIEW("True"));
		const FCbFieldView False = FindField(UTF8TEXTVIEW("False"));

		// Integer types format as 0/1 with full integer handling.
		TestSpec(True, ANSITEXTVIEW(":d"), ANSITEXTVIEW("1"));
		TestSpec(False, ANSITEXTVIEW(":d"), ANSITEXTVIEW("0"));
		TestSpec(True, ANSITEXTVIEW(":#x"), ANSITEXTVIEW("0x1"));
		TestSpec(True, ANSITEXTVIEW(":03d"), ANSITEXTVIEW("001"));

		// Anything else formats as true/false with fill, alignment, and width.
		TestSpec(True, ANSITEXTVIEW(":"), ANSITEXTVIEW("true"));
		TestSpec(True, ANSITEXTVIEW(":6"), ANSITEXTVIEW("true  "));
		TestSpec(True, ANSITEXTVIEW(":^6"), ANSITEXTVIEW(" true "));
		TestSpec(False, ANSITEXTVIEW(":>7"), ANSITEXTVIEW("  false"));
	}

	SECTION("FormatFieldValueWithSpec Locale Grouping")
	{
		const FCbFieldView Grouped = FindField(UTF8TEXTVIEW("Grouped"));
		const FCbFieldView NegGrouped = FindField(UTF8TEXTVIEW("NegGrouped"));
		const FCbFieldView Thousand = FindField(UTF8TEXTVIEW("Thousand"));
		const FCbFieldView GroupedFloat = FindField(UTF8TEXTVIEW("GroupedFloat"));

		// The 'L' flag groups the integral digits of decimal integers with an invariant ',' separator.
		TestSpec(Grouped, ANSITEXTVIEW(":L"), ANSITEXTVIEW("1,234,567"));
		TestSpec(Grouped, ANSITEXTVIEW(":Ld"), ANSITEXTVIEW("1,234,567"));
		TestSpec(NegGrouped, ANSITEXTVIEW(":Ld"), ANSITEXTVIEW("-1,234,567"));
		TestSpec(Thousand, ANSITEXTVIEW(":L"), ANSITEXTVIEW("1,000"));
		// Values with fewer than four integral digits are unchanged.
		TestSpec(FindField(UTF8TEXTVIEW("Int")), ANSITEXTVIEW(":L"), ANSITEXTVIEW("63"));
		TestSpec(FindField(UTF8TEXTVIEW("Zero")), ANSITEXTVIEW(":L"), ANSITEXTVIEW("0"));

		// The sign is part of the prefix and is not grouped.
		TestSpec(Grouped, ANSITEXTVIEW(":+L"), ANSITEXTVIEW("+1,234,567"));
		TestSpec(Grouped, ANSITEXTVIEW(": L"), ANSITEXTVIEW(" 1,234,567"));

		// Separators count toward the width, and a plain width applies right-aligned fill by default.
		TestSpec(Grouped, ANSITEXTVIEW(":12L"), ANSITEXTVIEW("   1,234,567"));
		TestSpec(Grouped, ANSITEXTVIEW(":<12L"), ANSITEXTVIEW("1,234,567   "));

		// Zero-padding fills with leading zeros that participate in grouping; the fill stops once the
		// field width is reached, so a separator that pushes the value past the width is kept.
		TestSpec(Thousand, ANSITEXTVIEW(":09Ld"), ANSITEXTVIEW("0,001,000"));
		TestSpec(Grouped, ANSITEXTVIEW(":013Ld"), ANSITEXTVIEW("0,001,234,567"));
		TestSpec(NegGrouped, ANSITEXTVIEW(":014Ld"), ANSITEXTVIEW("-0,001,234,567"));
		// An explicit alignment disables zero-fill even when grouping, matching std::format.
		TestSpec(Grouped, ANSITEXTVIEW(":>013Ld"), ANSITEXTVIEW("    1,234,567"));

		// Floats group the integral part only; the fractional part and exponent are untouched.
		TestSpec(GroupedFloat, ANSITEXTVIEW(":.1Lf"), ANSITEXTVIEW("1,234,567.5"));
		TestSpec(GroupedFloat, ANSITEXTVIEW(":.2Lf"), ANSITEXTVIEW("1,234,567.50"));
		TestSpec(GroupedFloat, ANSITEXTVIEW(":Lf"), ANSITEXTVIEW("1,234,567.500000"));
		TestSpec(GroupedFloat, ANSITEXTVIEW(":+.1Lf"), ANSITEXTVIEW("+1,234,567.5"));
		TestSpec(FindField(UTF8TEXTVIEW("OnePointFive")), ANSITEXTVIEW(":.1Lf"), ANSITEXTVIEW("1.5"));

		// The flag is ignored where grouping does not apply: non-decimal bases, non-finite floats,
		// strings, and booleans all format exactly as they would without 'L'.
		TestSpec(Grouped, ANSITEXTVIEW(":Lx"), ANSITEXTVIEW("12d687"));
		TestSpec(Grouped, ANSITEXTVIEW(":Lb"), ANSITEXTVIEW("100101101011010000111"));
		TestSpec(FindField(UTF8TEXTVIEW("Inf")), ANSITEXTVIEW(":Lf"), ANSITEXTVIEW("inf"));
		TestSpec(FindField(UTF8TEXTVIEW("Str")), ANSITEXTVIEW(":L"), UTF8TEXTVIEW("héllo"));
		TestSpec(FindField(UTF8TEXTVIEW("True")), ANSITEXTVIEW(":L"), ANSITEXTVIEW("true"));
	}

	SECTION("FormatFieldValueWithSpec Fallback Types")
	{
		// Types with no specifier support default-format and then apply fill, alignment, and width.
		TestSpec(FindField(UTF8TEXTVIEW("Hash")), ANSITEXTVIEW(":>45"), ANSITEXTVIEW("     700b0783bebf169c6d473141e82dd88c67f31ce2"));
		TestSpec(FindField(UTF8TEXTVIEW("Uuid")), ANSITEXTVIEW(":^40"), ANSITEXTVIEW("  b1718295-2b3d-3379-9948-ef46ee9de6c3  "));
		TestSpec(FindField(UTF8TEXTVIEW("DateTime")), ANSITEXTVIEW(":>26"), ANSITEXTVIEW("  2025-04-10T11:15:30.123Z"));
		TestSpec(FindField(UTF8TEXTVIEW("Null")), ANSITEXTVIEW(":^6"), ANSITEXTVIEW(" null "));
		TestSpec(FindField(UTF8TEXTVIEW("Null")), ANSITEXTVIEW(":^7"), ANSITEXTVIEW(" null  "));
		TestSpec(FindField(UTF8TEXTVIEW("Object")), ANSITEXTVIEW(":>30"), ANSITEXTVIEW(R"(      {"X": 1, "Y": 2, "Z": 3})"));
		TestSpec(FindField(UTF8TEXTVIEW("Array")), ANSITEXTVIEW(":<11"), ANSITEXTVIEW("[1, 2, 3]  "));

		// Inapplicable specifier parts are ignored and never fail.
		TestSpec(FindField(UTF8TEXTVIEW("Object")), ANSITEXTVIEW(":.2"), ANSITEXTVIEW(R"({"X": 1, "Y": 2, "Z": 3})"));
		TestSpec(FindField(UTF8TEXTVIEW("Null")), ANSITEXTVIEW(":+#08.1f"), ANSITEXTVIEW("null    "));
		TestSpec(FindField(UTF8TEXTVIEW("Hash")), ANSITEXTVIEW(":+#010.2x"), ANSITEXTVIEW("700b0783bebf169c6d473141e82dd88c67f31ce2"));
	}

	SECTION("Width And Precision Clamping And Dynamic Resolution")
	{
		// Static width clamps to 1024.
		{
			FFormatSpec Spec;
			CHECK(ParsesTo(ANSITEXTVIEW("{N:2000}"), Spec));
			TUtf8StringBuilder<2048> Message;
			FormatFieldValueWithSpec(Message, FindField(UTF8TEXTVIEW("Int")), Spec, -1, -1);
			CHECK(Message.Len() == 1024);
			CHECK(Message.ToView().EndsWith(UTF8TEXTVIEW("63")));
		}

		// Dynamic width clamps to 1024.
		{
			FFormatSpec Spec;
			CHECK(ParsesTo(ANSITEXTVIEW("{N:{W}}"), Spec));
			TUtf8StringBuilder<2048> Message;
			FormatFieldValueWithSpec(Message, FindField(UTF8TEXTVIEW("Int")), Spec, 99999, -1);
			CHECK(Message.Len() == 1024);
		}

		// Dynamic precision clamps to 1024.
		{
			FFormatSpec Spec;
			CHECK(ParsesTo(ANSITEXTVIEW("{N:.{P}f}"), Spec));
			TUtf8StringBuilder<2048> Message;
			FormatFieldValueWithSpec(Message, FindField(UTF8TEXTVIEW("Half")), Spec, -1, 5000);
			CHECK(Message.Len() == 1026);
			CHECK(Message.ToView().StartsWith(UTF8TEXTVIEW("0.5")));
		}

		// Unresolved dynamic references are absent.
		const FCbFieldView Double = FindField(UTF8TEXTVIEW("Double"));
		TestSpec(Double, ANSITEXTVIEW(":{W}.{P}f"), ANSITEXTVIEW("123.456000"), -1, -1);
		TestSpec(Double, ANSITEXTVIEW(":{W}.{P}f"), ANSITEXTVIEW("     123.5"), 10, 1);
		TestSpec(Double, ANSITEXTVIEW(":{W}"), ANSITEXTVIEW("123.456"), -1);
		TestSpec(FindField(UTF8TEXTVIEW("Str")), ANSITEXTVIEW(":.{P}"), UTF8TEXTVIEW("h\u00E9llo"), -1, -1);
	}

	SECTION("RewriteFormatWithoutSpecs")
	{
		TUtf8StringBuilder<128> Format;
		TUtf8StringBuilder<128> Out;
		TArray<FUtf8StringView> Paths;
		TArray<TOptional<FFormatSpec>> Specs;
		const auto Rewrite = [&](FAnsiStringView FormatText, ELogFormatDialect Dialect = ELogFormatDialect::Standard)
		{
			Format.Reset();
			Format << FormatText;
			Out.Reset();
			Paths.Reset();
			Specs.Reset();
			RewriteFormatWithoutSpecs(Out, Format.ToView(), Dialect, [&Paths, &Specs](FUtf8StringView FieldPath, const FFormatSpec* Spec)
			{
				Paths.Add(FieldPath);
				Specs.Emplace(Spec ? TOptional<FFormatSpec>(*Spec) : TOptional<FFormatSpec>());
			});
		};

		// Specifiers are stripped, escapes are respected, and OnField fires in textual order.
		Rewrite(ANSITEXTVIEW("A {{x}} {B} {C:>10} d"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("A {{x}} {B} {C} d")));
		REQUIRE(Paths.Num() == 2);
		CHECK(Paths[0].Equals(UTF8TEXTVIEW("B")));
		CHECK(Paths[1].Equals(UTF8TEXTVIEW("C")));
		CHECK_FALSE(Specs[0].IsSet());
		REQUIRE(Specs[1].IsSet());
		CHECK(Specs[1]->Align == FFormatSpec::EAlign::Right);
		CHECK((Specs[1]->bHasWidth && Specs[1]->Width == 10));

		// Nested width/precision references do not fire OnField.
		Rewrite(ANSITEXTVIEW("{A:{W}.{P}f}"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{A}")));
		REQUIRE(Paths.Num() == 1);
		CHECK(Paths[0].Equals(UTF8TEXTVIEW("A")));
		REQUIRE(Specs[0].IsSet());
		CHECK(Specs[0]->WidthRef.Equals(UTF8TEXTVIEW("W")));
		CHECK(Specs[0]->PrecisionRef.Equals(UTF8TEXTVIEW("P")));

		// Every occurrence fires, with its own specifier.
		Rewrite(ANSITEXTVIEW("{X:.1f} {X:.3f}"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{X} {X}")));
		REQUIRE(Specs.Num() == 2);
		CHECK(Specs[0]->Precision == 1);
		CHECK(Specs[1]->Precision == 3);

		// Escaped braces adjacent to a specifier.
		Rewrite(ANSITEXTVIEW("{{{D:.1f}}}"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{{{D}}}")));
		REQUIRE(Paths.Num() == 1);
		CHECK(Paths[0].Equals(UTF8TEXTVIEW("D")));

		// Malformed references and specifiers copy through unchanged without firing OnField.
		Rewrite(ANSITEXTVIEW("{A:??} {B}"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{A:??} {B}")));
		REQUIRE(Paths.Num() == 1);
		CHECK(Paths[0].Equals(UTF8TEXTVIEW("B")));
		Rewrite(ANSITEXTVIEW("{A"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{A")));
		CHECK(Paths.Num() == 0);
		Rewrite(ANSITEXTVIEW("{:5} } }}"));
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{:5} } }}")));
		CHECK(Paths.Num() == 0);

		// The localized dialect respects backtick escapes and copies modifiers through.
		Rewrite(ANSITEXTVIEW("`{N`} `` {N:.2f}|plural(one=a,other=b)"), ELogFormatDialect::Localized);
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("`{N`} `` {N}|plural(one=a,other=b)")));
		REQUIRE(Paths.Num() == 1);
		CHECK(Paths[0].Equals(UTF8TEXTVIEW("N")));
		REQUIRE(Specs[0].IsSet());
		CHECK(Specs[0]->Precision == 2);
		Rewrite(ANSITEXTVIEW("{M}|plural(one=a,other=b)"), ELogFormatDialect::Localized);
		CHECK(Out.ToView().Equals(ANSITEXTVIEW("{M}|plural(one=a,other=b)")));
		REQUIRE(Paths.Num() == 1);
		CHECK_FALSE(Specs[0].IsSet());
	}

	SECTION("TryMapSpecToNumberFormatting")
	{
		const auto Map = [&ParseSpec](
			FAnsiStringView FormatText,
			ECbFieldType FieldType,
			FNumberFormattingOptions& OutOptions,
			bool& bOutIsNoOp,
			int32 DynamicWidth = -1,
			int32 DynamicPrecision = -1) -> bool
		{
			FFormatSpec Spec;
			CHECK(ParseSpec(FormatText, Spec) != INDEX_NONE);
			OutOptions = FNumberFormattingOptions();
			bOutIsNoOp = false;
			return TryMapSpecToNumberFormatting(Spec, FieldType, DynamicWidth, DynamicPrecision, OutOptions, bOutIsNoOp);
		};

		const auto IsNotMappable = [&Map](FAnsiStringView FormatText, ECbFieldType FieldType, int32 DynamicWidth = -1, int32 DynamicPrecision = -1) -> bool
		{
			FNumberFormattingOptions Options;
			bool bIsNoOp = false;
			return !Map(FormatText, FieldType, Options, bIsNoOp, DynamicWidth, DynamicPrecision);
		};

		FNumberFormattingOptions Options;
		bool bIsNoOp = false;

		// No-op specifiers keep the raw numeric argument.
		CHECK(Map(ANSITEXTVIEW("{N:}"), ECbFieldType::IntegerPositive, Options, bIsNoOp));
		CHECK(bIsNoOp);
		CHECK(Map(ANSITEXTVIEW("{N:d}"), ECbFieldType::IntegerNegative, Options, bIsNoOp));
		CHECK(bIsNoOp);
		CHECK(Map(ANSITEXTVIEW("{N:}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK(bIsNoOp);

		// Precision with no type on a float caps the fractional digits.
		CHECK(Map(ANSITEXTVIEW("{N:.2}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK_FALSE(bIsNoOp);
		CHECK(Options.MinimumFractionalDigits == 0);
		CHECK(Options.MaximumFractionalDigits == 2);

		// Fixed-point types use exact fractional digits, defaulting to six.
		CHECK(Map(ANSITEXTVIEW("{N:.2f}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK_FALSE(bIsNoOp);
		CHECK(Options.MinimumFractionalDigits == 2);
		CHECK(Options.MaximumFractionalDigits == 2);
		CHECK(Map(ANSITEXTVIEW("{N:f}"), ECbFieldType::Float32, Options, bIsNoOp));
		CHECK(Options.MinimumFractionalDigits == 6);
		CHECK(Options.MaximumFractionalDigits == 6);

		// The plus sign maps to AlwaysSign.
		CHECK(Map(ANSITEXTVIEW("{N:+d}"), ECbFieldType::IntegerPositive, Options, bIsNoOp));
		CHECK_FALSE(bIsNoOp);
		CHECK(Options.AlwaysSign);
		CHECK(Map(ANSITEXTVIEW("{N:+}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK_FALSE(bIsNoOp);
		CHECK(Options.AlwaysSign);
		CHECK(Map(ANSITEXTVIEW("{N:+.1f}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK((Options.AlwaysSign && Options.MinimumFractionalDigits == 1 && Options.MaximumFractionalDigits == 1));

		// Zero-padded width on an integer maps to minimum integral digits without grouping.
		CHECK(Map(ANSITEXTVIEW("{N:08d}"), ECbFieldType::IntegerPositive, Options, bIsNoOp));
		CHECK_FALSE(bIsNoOp);
		CHECK(Options.MinimumIntegralDigits == 8);
		CHECK_FALSE(Options.UseGrouping);

		// Dynamic precision maps when it resolves and does not map when it is unresolved.
		CHECK(Map(ANSITEXTVIEW("{N:.{P}f}"), ECbFieldType::Float64, Options, bIsNoOp, -1, 3));
		CHECK(Options.MinimumFractionalDigits == 3);
		CHECK(Options.MaximumFractionalDigits == 3);
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:.{P}f}"), ECbFieldType::Float64, -1, -1));
		CHECK(Map(ANSITEXTVIEW("{N:0{W}d}"), ECbFieldType::IntegerPositive, Options, bIsNoOp, 8, -1));
		CHECK(Options.MinimumIntegralDigits == 8);
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:0{W}d}"), ECbFieldType::IntegerPositive, -1, -1));

		// The locale flag is ignored in localized formatting because culture-aware grouping is
		// already implied, so a spec with 'L' maps exactly like the same spec without it.
		CHECK(Map(ANSITEXTVIEW("{N:Ld}"), ECbFieldType::IntegerPositive, Options, bIsNoOp));
		CHECK(bIsNoOp);
		CHECK(Map(ANSITEXTVIEW("{N:L}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK(bIsNoOp);
		CHECK(Map(ANSITEXTVIEW("{N:+Ld}"), ECbFieldType::IntegerPositive, Options, bIsNoOp));
		CHECK_FALSE(bIsNoOp);
		CHECK(Options.AlwaysSign);
		CHECK(Map(ANSITEXTVIEW("{N:.2Lf}"), ECbFieldType::Float64, Options, bIsNoOp));
		CHECK((Options.MinimumFractionalDigits == 2 && Options.MaximumFractionalDigits == 2));
		CHECK(Map(ANSITEXTVIEW("{N:08Ld}"), ECbFieldType::IntegerPositive, Options, bIsNoOp));
		CHECK((Options.MinimumIntegralDigits == 8 && !Options.UseGrouping));

		// Everything else requires invariant pre-formatting.
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:#x}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:b}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N: d}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:<5d}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:5d}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:0d}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:.2d}"), ECbFieldType::IntegerPositive));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:e}"), ECbFieldType::Float64));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:g}"), ECbFieldType::Float64));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:a}"), ECbFieldType::Float64));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:d}"), ECbFieldType::Float64));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:012f}"), ECbFieldType::Float64));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:.2f}"), ECbFieldType::String));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:}"), ECbFieldType::String));
		CHECK(IsNotMappable(ANSITEXTVIEW("{N:}"), ECbFieldType::Hash));
	}
}

} // UE::Logging::Private

#endif // WITH_TESTS
