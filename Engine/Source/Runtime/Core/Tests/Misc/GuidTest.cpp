// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "Async/ParallelFor.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Misc/CString.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "Hash/Blake3.h"
#include "Misc/StringBuilder.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "TestHarness.h"
#include "UObject/PropertyPortFlags.h"

#include <type_traits>

namespace UE::Core::Private::GuidTest
{
	static constexpr FGuid ExpectedGuid(0x8EB801A8, 0x42F24754, 0x935C9965, 0xC63C7A09);
}

TEST_CASE("System::Core::Misc::Guid::StaticChecks", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::GuidTest;

	// Compile-time construction from every format supported in constant expressions	STATIC_CHECK(FGuid(TEXT("8EB801A842F24754935C9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("8eb801a842f24754935c9965c63c7a09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("8EB801A8-42F24754-935C9965-C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(TEXT("8EB801A842f24754935C9965c63C7a09")) == ExpectedGuid);

	// Compile-time construction from every string type
	STATIC_CHECK(FGuid(TEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid("8EB801A8-42F2-4754-935C-9965C63C7A09") == ExpectedGuid);
	STATIC_CHECK(FGuid(ANSITEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(UTF8TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(UTF8TEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(WIDETEXT("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);
	STATIC_CHECK(FGuid(WIDETEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A09")) == ExpectedGuid);

	// Constructing from a string must be explicit
	STATIC_CHECK(!std::is_convertible_v<const TCHAR*, FGuid>);
	STATIC_CHECK(!std::is_convertible_v<FString, FGuid>);
	STATIC_CHECK(std::is_constructible_v<FGuid, FString>);
	STATIC_CHECK(std::is_constructible_v<FGuid, FStringView>);
	STATIC_CHECK(std::is_constructible_v<FGuid, FAnsiStringView>);
	STATIC_CHECK(std::is_constructible_v<FGuid, FUtf8StringView>);
	STATIC_CHECK(std::is_constructible_v<FGuid, FWideStringView>);
	STATIC_CHECK(!std::is_constructible_v<FGuid, int32>);

	// ANSI strings are valid UTF-8 but not the other way around
	STATIC_CHECK(std::is_convertible_v<FAnsiStringView, FUtf8StringView>);
	STATIC_CHECK(!std::is_convertible_v<FUtf8StringView, FAnsiStringView>);
}

TEST_CASE("System::Core::Misc::Guid", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	FGuid g = FGuid(0x8EB801A8, 0x42F24754, 0x935C9965, 0xC63C7A09);

	// string conversions
	CHECK(g.ToString() == g.ToString(EGuidFormats::Digits));
	CHECK(g.ToString(EGuidFormats::Digits) == TEXT("8EB801A842F24754935C9965C63C7A09"));
	CHECK(g.ToString(EGuidFormats::DigitsLower) == TEXT("8eb801a842f24754935c9965c63c7a09"));
	CHECK(g.ToString(EGuidFormats::DigitsWithHyphens) == TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"));
	CHECK(g.ToString(EGuidFormats::DigitsWithHyphensLower) == TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"));
	CHECK(g.ToString(EGuidFormats::DigitsWithHyphensInBraces) == TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"));
	CHECK(g.ToString(EGuidFormats::DigitsWithHyphensInParentheses) == TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"));
	CHECK(g.ToString(EGuidFormats::HexValuesInBraces) == TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"));
	CHECK(g.ToString(EGuidFormats::UniqueObjectGuid) == TEXT("8EB801A8-42F24754-935C9965-C63C7A09"));
	CHECK(g.ToString(EGuidFormats::Short) == TEXT("jrgBqELyR1STXJllxjx6CQ"));
	CHECK(g.ToString(EGuidFormats::Base36Encoded) == TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"));

	// AppendString must append to existing builder content (non-empty offset), and the
	// Ansi/Utf8/Wide builder overloads are exercised directly here (ToString only covers FString).
	{
		TAnsiStringBuilder<128> AnsiBuilder;
		AnsiBuilder << "PREFIX:";
		g.AppendString(AnsiBuilder, EGuidFormats::DigitsWithHyphens);
		CHECK(FString(AnsiBuilder.ToString()) == TEXT("PREFIX:8EB801A8-42F2-4754-935C-9965C63C7A09"));

		TUtf8StringBuilder<128> Utf8Builder;
		Utf8Builder << "PREFIX:";
		g.AppendString(Utf8Builder, EGuidFormats::HexValuesInBraces);
		CHECK(FString(Utf8Builder.ToString()) == TEXT("PREFIX:{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"));

		TStringBuilder<128> WideBuilder;
		WideBuilder << TEXT("PREFIX:");
		g.AppendString(WideBuilder, EGuidFormats::UniqueObjectGuid);
		CHECK(FString(WideBuilder.ToString()) == TEXT("PREFIX:8EB801A8-42F24754-935C9965-C63C7A09"));
	}

	// Edge values: all-zero and all-ones GUIDs across every format.
	{
		const FGuid Zero(0, 0, 0, 0);
		CHECK(Zero.ToString(EGuidFormats::Digits) == TEXT("00000000000000000000000000000000"));
		CHECK(Zero.ToString(EGuidFormats::DigitsWithHyphens) == TEXT("00000000-0000-0000-0000-000000000000"));
		CHECK(Zero.ToString(EGuidFormats::HexValuesInBraces) == TEXT("{0x00000000,0x0000,0x0000,{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}}"));
		CHECK(Zero.ToString(EGuidFormats::UniqueObjectGuid) == TEXT("00000000-00000000-00000000-00000000"));

		const FGuid Max(0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF);
		CHECK(Max.ToString(EGuidFormats::Digits) == TEXT("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"));
		CHECK(Max.ToString(EGuidFormats::DigitsLower) == TEXT("ffffffffffffffffffffffffffffffff"));
		CHECK(Max.ToString(EGuidFormats::DigitsWithHyphens) == TEXT("FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF"));
		CHECK(Max.ToString(EGuidFormats::HexValuesInBraces) == TEXT("{0xFFFFFFFF,0xFFFF,0xFFFF,{0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}}"));
	}

	// parsing valid strings (exact)
	FGuid g2_1;

	CHECK(FGuid::ParseExact(TEXT("8EB801A842F24754935C9965C63C7A09"), EGuidFormats::Digits, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("8eb801a842f24754935c9965c63c7a09"), EGuidFormats::DigitsLower, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"), EGuidFormats::DigitsWithHyphens, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"), EGuidFormats::DigitsWithHyphensLower, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"), EGuidFormats::DigitsWithHyphensInBraces, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"), EGuidFormats::DigitsWithHyphensInParentheses, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"), EGuidFormats::HexValuesInBraces, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("8EB801A8-42F24754-935C9965-C63C7A09"), EGuidFormats::UniqueObjectGuid, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("jrgBqELyR1STXJllxjx6CQ"), EGuidFormats::Short, g2_1));
	CHECK(g2_1 == g);

	CHECK(FGuid::ParseExact(TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"), EGuidFormats::Base36Encoded, g2_1));
	CHECK(g2_1 == g);

	// parsing invalid strings (exact)
	FGuid g2_2;

	CHECK_FALSE(FGuid::ParseExact(TEXT("8EB801A842F24754935C9965C63C7A0"), EGuidFormats::Digits, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("8EB801A842F24754935C9965C63C7AZZ"), EGuidFormats::Digits, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A0"), EGuidFormats::DigitsWithHyphens, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("8EB801A8X42F2-4754-935C-9965C63C7A09"), EGuidFormats::DigitsWithHyphens, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A0}"), EGuidFormats::DigitsWithHyphensInBraces, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("X8EB801A8-42F2-4754-935C-9965C63C7A09}"), EGuidFormats::DigitsWithHyphensInBraces, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("X8EB801A8-42F2-4754-935C-9965C63C7A09)"), EGuidFormats::DigitsWithHyphensInParentheses, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}"), EGuidFormats::HexValuesInBraces, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("8EB801A8-42F24754-935C9965-C63C7A0"), EGuidFormats::UniqueObjectGuid, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("jrgBqELyR1STXJllxjx6C"), EGuidFormats::Short, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT("8G6AE9Y611ZZEZH170EF9Y6F"), EGuidFormats::Base36Encoded, g2_2));
	CHECK_FALSE(FGuid::ParseExact(TEXT(""), EGuidFormats::Digits, g2_2));

	// parsing valid strings (automatic)
	FGuid g3_1;

	CHECK(FGuid::Parse(TEXT("8EB801A842F24754935C9965C63C7A09"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("8eb801a842f24754935c9965c63c7a09"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("8EB801A8-42F24754-935C9965-C63C7A09"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("jrgBqELyR1STXJllxjx6CQ"), g3_1));
	CHECK(g3_1 == g);

	CHECK(FGuid::Parse(TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"), g3_1));
	CHECK(g3_1 == g);

	// parsing invalid strings (automatic)
	FGuid g3_2;

	CHECK_FALSE(FGuid::Parse(TEXT(""), g3_2));
	CHECK_FALSE(FGuid::Parse(TEXT("ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ"), g3_2));
	CHECK_FALSE(FGuid::Parse(TEXT("8EB801A842F2"), g3_2));

	// GUID validation
	FGuid g4_1 = FGuid::NewGuid();

	CHECK(g4_1.IsValid());

	g4_1.Invalidate();

	CHECK_FALSE(g4_1.IsValid());

	// GUID creation from MD5 hash
	FMD5 MD5;
	ANSICHAR String[] = "Construct Guid from MD5 hash";
	MD5.Update((uint8*)String, sizeof(String) - 1);
	FMD5Hash Hash;
	Hash.Set(MD5);
	CHECK(LexToString(Hash) == TEXT("e500d989a5db77bc696e79ee785f4a69"));

	FGuid g5_1(MD5HashToGuid(Hash));
	CHECK(g5_1.ToString() == TEXT("89d900e5bc77dba5ee796e69694a5f78"));

	// GUID combines
	const FGuid g6_0;
	const FGuid g6_1(TEXT("e500d989a5db77bc696e79ee785f4a69"));
	const FGuid g6_2(TEXT("89d900e5bc77dba5ee796e69694a5f78"));
	const FGuid g6_3(TEXT("43be1e3368afb993e98aaa574a6d550f"));

	CHECK(FGuid::Combine(g6_1, g6_2) == g6_3);
	CHECK(!FGuid::CombineValid(g6_0, g6_0).IsValid());
	CHECK(FGuid::CombineValid(g6_1, g6_0) == g6_1);
	CHECK(FGuid::CombineValid(g6_0, g6_1) == g6_1);
	CHECK(FGuid::CombineValid(g6_1, g6_2) == g6_3);
}

TEST_CASE("System::Core::Misc::Guid::StringConstruction", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::GuidTest;

	// Runtime construction must accept every format Parse accepts, including the ones constant evaluation cannot
	const TCHAR* const ValidStrings[] =
	{
		TEXT("8EB801A842F24754935C9965C63C7A09"),
		TEXT("8eb801a842f24754935c9965c63c7a09"),
		TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"),
		TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"),
		TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"),
		TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"),
		TEXT("8EB801A8-42F24754-935C9965-C63C7A09"),
		TEXT("jrgBqELyR1STXJllxjx6CQ"),
		TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"),
	};

	for (const TCHAR* ValidString : ValidStrings)
	{
		CAPTURE(ValidString);
		const FString String(ValidString);
		CHECK(FGuid(ValidString) == ExpectedGuid);
		CHECK(FGuid(String) == ExpectedGuid);
		CHECK(FGuid(FStringView(String)) == ExpectedGuid);
		CHECK(FGuid(FWideStringView(ValidString)) == ExpectedGuid);

		TStringBuilder<80> Builder;
		Builder << ValidString;
		CHECK(FGuid(Builder) == ExpectedGuid);

		// All of the strings above are ASCII so narrowing them is lossless
		const FTCHARToUTF8 Narrow(ValidString);
		const FUtf8StringView Utf8View(Narrow.Get(), Narrow.Length());
		CHECK(FGuid(Utf8View) == ExpectedGuid);
		const FAnsiStringView AnsiView(reinterpret_cast<const ANSICHAR*>(Narrow.Get()), Narrow.Length());
		CHECK(FGuid(AnsiView) == ExpectedGuid);
	}

	// Strings which cannot be parsed give an invalid GUID
	const TCHAR* const InvalidStrings[] =
	{
		TEXT(""),
		TEXT("8EB801A842F2"),
		TEXT("ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ"),
		TEXT("8EB801A8X42F2-4754-935C-9965C63C7A09"),
		TEXT("X8EB801A8-42F2-4754-935C-9965C63C7A09}"),
		TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09)"),
		TEXT("{0X8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"),
	};

	for (const TCHAR* InvalidString : InvalidStrings)
	{
		CAPTURE(InvalidString);
		CHECK_FALSE(FGuid(InvalidString).IsValid());
		CHECK_FALSE(FGuid(FString(InvalidString)).IsValid());
	}

	// The all-zero GUID is what an invalid GUID looks like, so parsing it succeeds but the result is still invalid
	CHECK_FALSE(FGuid(TEXT("00000000000000000000000000000000")).IsValid());

	// Only the part of a char array up to the null terminator is the string
	const TCHAR PaddedBuffer[64] = TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09");
	CHECK(FGuid(PaddedBuffer) == ExpectedGuid);

	// Compile-time construction produces the same value as runtime construction
	constexpr FGuid ConstexprGuid(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"));
	CHECK(ConstexprGuid == FGuid(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09")));
	CHECK(ConstexprGuid.A == uint32(0x8EB801A8));
	CHECK(ConstexprGuid.B == uint32(0x42F24754));
	CHECK(ConstexprGuid.C == uint32(0x935C9965));
	CHECK(ConstexprGuid.D == uint32(0xC63C7A09));

	// Round trip through every format ToString supports
	const FGuid Original(0x01234567, 0x89ABCDEF, 0xFEDCBA98, 0x76543210);
	for (const EGuidFormats Format : { EGuidFormats::Digits, EGuidFormats::DigitsLower, EGuidFormats::DigitsWithHyphens, EGuidFormats::DigitsWithHyphensLower,
		EGuidFormats::DigitsWithHyphensInBraces, EGuidFormats::DigitsWithHyphensInParentheses, EGuidFormats::HexValuesInBraces,
		EGuidFormats::UniqueObjectGuid, EGuidFormats::Short, EGuidFormats::Base36Encoded })
	{
		CAPTURE(int32(Format));
		CHECK(FGuid(Original.ToString(Format)) == Original);
	}
}

TEST_CASE("System::Core::Misc::Guid::StringViewParse", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::GuidTest;

	struct FFormatCase
	{
		EGuidFormats Format;
		FAnsiStringView String;
	};

	const FFormatCase Cases[] =
	{
		{ EGuidFormats::Digits, ANSITEXTVIEW("8EB801A842F24754935C9965C63C7A09") },
		{ EGuidFormats::DigitsLower, ANSITEXTVIEW("8eb801a842f24754935c9965c63c7a09") },
		{ EGuidFormats::DigitsWithHyphens, ANSITEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A09") },
		{ EGuidFormats::DigitsWithHyphensLower, ANSITEXTVIEW("8eb801a8-42f2-4754-935c-9965c63c7a09") },
		{ EGuidFormats::DigitsWithHyphensInBraces, ANSITEXTVIEW("{8EB801A8-42F2-4754-935C-9965C63C7A09}") },
		{ EGuidFormats::DigitsWithHyphensInParentheses, ANSITEXTVIEW("(8EB801A8-42F2-4754-935C-9965C63C7A09)") },
		{ EGuidFormats::HexValuesInBraces, ANSITEXTVIEW("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}") },
		{ EGuidFormats::UniqueObjectGuid, ANSITEXTVIEW("8EB801A8-42F24754-935C9965-C63C7A09") },
		{ EGuidFormats::Short, ANSITEXTVIEW("jrgBqELyR1STXJllxjx6CQ") },
		{ EGuidFormats::Base36Encoded, ANSITEXTVIEW("8G6AE9Y611ZZEZH170EF9Y6FD") },
	};

	for (const FFormatCase& Case : Cases)
	{
		const FString Description = FString::ConstructFromPtrSize(Case.String.GetData(), Case.String.Len());
		CAPTURE(*Description, int32(Case.Format));
		const FUtf8StringView Utf8View(Case.String);
		const FWideStringView WideView(Description);

		FGuid Parsed;

		CHECK(FGuid::ParseExact(Utf8View, Case.Format, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::ParseExact(Case.String, Case.Format, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::ParseExact(WideView, Case.Format, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::Parse(Utf8View, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::Parse(Case.String, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::Parse(WideView, Parsed));
		CHECK(Parsed == ExpectedGuid);

		// The existing overloads still have to reach the wide implementation
		Parsed.Invalidate();
		CHECK(FGuid::Parse(*Description, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::Parse(Description, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::ParseExact(*Description, Case.Format, Parsed));
		CHECK(Parsed == ExpectedGuid);

		Parsed.Invalidate();
		CHECK(FGuid::ParseExact(Description, Case.Format, Parsed));
		CHECK(Parsed == ExpectedGuid);
	}

	const FAnsiStringView InvalidStrings[] =
	{
		ANSITEXTVIEW(""),
		ANSITEXTVIEW("8EB801A842F2"),
		ANSITEXTVIEW("8EB801A842F24754935C9965C63C7AZZ"),
		ANSITEXTVIEW("8EB801A8X42F2-4754-935C-9965C63C7A09"),
		ANSITEXTVIEW("X8EB801A8-42F2-4754-935C-9965C63C7A09}"),
		ANSITEXTVIEW("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}"),
		ANSITEXTVIEW("jrgBqELyR1STXJllxjx6C"),
		ANSITEXTVIEW("8G6AE9Y611ZZEZH170EF9Y6F"),
	};

	for (const FAnsiStringView InvalidString : InvalidStrings)
	{
		const FString Description = FString::ConstructFromPtrSize(InvalidString.GetData(), InvalidString.Len());
		CAPTURE(*Description);
		FGuid Parsed;
		CHECK_FALSE(FGuid::Parse(FUtf8StringView(InvalidString), Parsed));
		CHECK_FALSE(FGuid::Parse(FWideStringView(Description), Parsed));
		CHECK_FALSE(FGuid::ParseExact(FUtf8StringView(InvalidString), EGuidFormats::DigitsWithHyphens, Parsed));
		CHECK_FALSE(FGuid::ParseExact(FWideStringView(Description), EGuidFormats::DigitsWithHyphens, Parsed));
	}

	// Non-ASCII characters are never valid digits
	FGuid Parsed;
	CHECK_FALSE(FGuid::Parse(UTF8TEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A0\u00E9"), Parsed));
	CHECK_FALSE(FGuid::Parse(WIDETEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A0\u00E9"), Parsed));
}

TEST_CASE("System::Core::Misc::Guid::Conversions", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::GuidTest;

	const FGuid Zero;
	const FGuid Max(0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF);

	// Every format reads back what it writes at both ends of the range
	for (const EGuidFormats Format : { EGuidFormats::Digits, EGuidFormats::DigitsLower, EGuidFormats::DigitsWithHyphens, EGuidFormats::DigitsWithHyphensLower,
		EGuidFormats::DigitsWithHyphensInBraces, EGuidFormats::DigitsWithHyphensInParentheses, EGuidFormats::HexValuesInBraces,
		EGuidFormats::UniqueObjectGuid, EGuidFormats::Short, EGuidFormats::Base36Encoded })
	{
		for (const FGuid& Value : { Zero, Max })
		{
			const FString Text = Value.ToString(Format);
			CAPTURE(*Text, int32(Format));
			FGuid Parsed;
			CHECK(FGuid::ParseExact(Text, Format, Parsed));
			CHECK(Parsed == Value);
			Parsed = FGuid(0x1, 0x2, 0x3, 0x4);
			CHECK(FGuid::Parse(Text, Parsed));
			CHECK(Parsed == Value);
		}
	}

	// Hex formats read either case, whichever case they write; Base36 only reads uppercase
	FGuid CaseParsed;
	CHECK(FGuid::ParseExact(TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"), EGuidFormats::DigitsWithHyphens, CaseParsed));
	CHECK(CaseParsed == ExpectedGuid);
	CHECK(FGuid::ParseExact(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"), EGuidFormats::DigitsWithHyphensLower, CaseParsed));
	CHECK(CaseParsed == ExpectedGuid);
	CHECK(FGuid::ParseExact(TEXT("8eb801a842f24754935c9965c63c7a09"), EGuidFormats::Digits, CaseParsed));
	CHECK(CaseParsed == ExpectedGuid);
	CHECK(FGuid::ParseExact(TEXT("{8eb801a8-42F2-4754-935c-9965C63C7A09}"), EGuidFormats::DigitsWithHyphensInBraces, CaseParsed));
	CHECK(CaseParsed == ExpectedGuid);
	CHECK_FALSE(FGuid::ParseExact(ExpectedGuid.ToString(EGuidFormats::Base36Encoded).ToLower(), EGuidFormats::Base36Encoded, CaseParsed));

	// Text export and import, as properties, config and copy and paste use them: the Digits form
	FString Exported(TEXT("Prefix:"));
	CHECK(ExpectedGuid.ExportTextItem(Exported, FGuid(), nullptr, PPF_None, nullptr));
	CHECK(Exported == TEXT("Prefix:8EB801A842F24754935C9965C63C7A09"));

	FGuid Imported;
	const TCHAR* Buffer = TEXT("8eb801a842f24754935c9965c63c7a09,Next");
	CHECK(Imported.ImportTextItem(Buffer, PPF_None, nullptr, nullptr));
	CHECK(Imported == ExpectedGuid);
	CHECK(FStringView(Buffer) == TEXTVIEW(",Next"));

	const TCHAR* ShortBuffer = TEXT("8EB801A842F24754935C9965C63C7A0");
	CHECK_FALSE(Imported.ImportTextItem(ShortBuffer, PPF_None, nullptr, nullptr));
	const TCHAR* HyphenatedBuffer = TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09");
	CHECK_FALSE(Imported.ImportTextItem(HyphenatedBuffer, PPF_None, nullptr, nullptr));
	CHECK(FStringView(HyphenatedBuffer) == TEXTVIEW("8EB801A8-42F2-4754-935C-9965C63C7A09"));

	// Lex conversions and string builders
	CHECK(LexToString(ExpectedGuid) == TEXT("8EB801A842F24754935C9965C63C7A09"));
	FGuid Lexed;
	LexFromString(Lexed, TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"));
	CHECK(Lexed == ExpectedGuid);

	TStringBuilder<64> Builder;
	Builder << ExpectedGuid;
	CHECK(Builder.ToView() == TEXTVIEW("8eb801a8-42f2-4754-935c-9965c63c7a09"));

	// Binary archive: the four parts in order
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FGuid Written = ExpectedGuid;
		Writer << Written;
		CHECK(Bytes.Num() == 16);

		uint32 Parts[4] = {};
		FMemoryReader PartReader(Bytes);
		PartReader << Parts[0] << Parts[1] << Parts[2] << Parts[3];
		CHECK(Parts[0] == ExpectedGuid.A);
		CHECK(Parts[1] == ExpectedGuid.B);
		CHECK(Parts[2] == ExpectedGuid.C);
		CHECK(Parts[3] == ExpectedGuid.D);

		FGuid Read;
		FMemoryReader Reader(Bytes);
		Reader << Read;
		CHECK(Read == ExpectedGuid);
	}

	// Structured archive, through the binary formatter
	{
		TArray<uint8> Bytes;
		{
			FMemoryWriter Writer(Bytes);
			FStructuredArchiveFromArchive Adapter(Writer);
			FGuid Written = ExpectedGuid;
			Adapter.GetSlot() << Written;
		}
		FGuid Read;
		{
			FMemoryReader Reader(Bytes);
			FStructuredArchiveFromArchive Adapter(Reader);
			Adapter.GetSlot() << Read;
		}
		CHECK(Read == ExpectedGuid);
	}

	// Hashing
	CHECK(GetTypeHash(ExpectedGuid) == GetTypeHash(FGuid(0x8EB801A8, 0x42F24754, 0x935C9965, 0xC63C7A09)));
	CHECK(GetTypeHash(ExpectedGuid) != GetTypeHash(Max));
	CHECK(GetTypeHash(ExpectedGuid) != GetTypeHash(Zero));

	// Deterministic creation
	const FGuid FromPath = FGuid::NewDeterministicGuid(TEXT("/Game/Maps/Sample.Sample"));
	CHECK(FromPath.IsValid());
	CHECK(FGuid::NewDeterministicGuid(TEXT("/Game/Maps/Sample.Sample")) == FromPath);
	CHECK(FGuid::NewDeterministicGuid(TEXT("/Game/Maps/Sample.Sample"), 1) != FromPath);
	CHECK(FGuid::NewDeterministicGuid(TEXT("/Game/Maps/Other.Other")) != FromPath);

	const ANSICHAR HashedText[] = "Construct Guid from Blake3 hash";
	const FGuid FromHash = FGuid::NewGuidFromHash(FBlake3::HashBuffer(HashedText, sizeof(HashedText) - 1));
	CHECK(FromHash.IsValid());
	CHECK(FGuid::NewGuidFromHash(FBlake3::HashBuffer(HashedText, sizeof(HashedText) - 1)) == FromHash);
	CHECK(FGuid::NewGuidFromHash(FBlake3::HashBuffer(HashedText, sizeof(HashedText) - 2)) != FromHash);
}

TEST_CASE("System::Core::Misc::GuidGeneration::NewGuidFromRandom", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	const FGuid First = FGuid::NewGuidFromRandom();
	const FGuid Second = FGuid::NewGuidFromRandom();
	CHECK(First != Second);
	for (const FGuid& Guid : { First, Second })
	{
		const FString Text = Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
		CHECK(Text[14] == TEXT('4'));
		CHECK(FCString::Strchr(TEXT("89ab"), Text[19]) != nullptr);
	}
}

TEST_CASE("System::Core::Misc::GuidGeneration::NewGuid", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	const FGuid First = FGuid::NewGuid();
	const FGuid Second = FGuid::NewGuid();
	CHECK(First != Second);
	for (const FGuid& Guid : { First, Second })
	{
		// The version is not guaranteed, but the variant is RFC 9562 on every platform.
		CHECK(Guid.IsValid());
		const FString Text = Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
		CHECK(FCString::Strchr(TEXT("89ab"), Text[19]) != nullptr);
	}
}

TEST_CASE("System::Core::Misc::GuidGeneration::NewGuidFromTimeAndRandom", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	// The timestamp counts 1/4096ths of a millisecond. A and the high half of B hold the milliseconds, and the low 12 bits of B the fraction.
	auto GetTimestamp = [](const FGuid& Guid)
	{
		return (static_cast<int64>(Guid.A) << 28) | (static_cast<int64>(Guid.B >> 16) << 12) | (Guid.B & 0xfff);
	};
	auto ReadClock = []
	{
		constexpr int64 NanosecondsPerMillisecond = 1'000'000;
		const int64 Nanoseconds = FPlatformTime::UnixTimeNanoseconds();
		return ((Nanoseconds / NanosecondsPerMillisecond) << 12) | ((Nanoseconds % NanosecondsPerMillisecond) * 4096 / NanosecondsPerMillisecond);
	};

	// The timestamp is at least the clock reading before the call, and at most the later of the clock reading after it and one step past
	// the previous GUID's timestamp.
	const int64 Previous = GetTimestamp(FGuid::NewGuidFromTimeAndRandom());
	const int64 Before = ReadClock();
	const FGuid Guid = FGuid::NewGuidFromTimeAndRandom();
	const int64 After = ReadClock();

	CHECK(Guid.IsValid());
	CHECK(((Guid.B >> 12) & 0xf) == 7);
	CHECK((Guid.C >> 30) == 0b10);

	const int64 Timestamp = GetTimestamp(Guid);
	// A clock that steps back between the two readings, such as an estimated UTC clock rebasing, gives no lower bound.
	if (After >= Before)
	{
		CHECK(Timestamp >= Before);
	}
	CHECK(Timestamp <= FMath::Max(After, Previous + 1));

	const FString Text = Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
	CHECK(Text[14] == TEXT('7'));
	CHECK(FCString::Strchr(TEXT("89ab"), Text[19]) != nullptr);
}

TEST_CASE("System::Core::Misc::GuidGeneration::NewGuidFromTimeAndRandomOrder", "[Core][Guid][ApplicationContextMask][SmokeFilter]")
{
	// Each worker makes enough GUIDs that many share a clock reading.
	constexpr int32 NumWorkers = 4;
	constexpr int32 NumPerWorker = 10'000;
	TArray<FGuid> Guids[NumWorkers];
	ParallelFor(NumWorkers, [&Guids](int32 Worker)
	{
		Guids[Worker].Reserve(NumPerWorker);
		for (int32 Index = 0; Index < NumPerWorker; ++Index)
		{
			Guids[Worker].Add(FGuid::NewGuidFromTimeAndRandom());
		}
	});

	TSet<FGuid> Unique;
	for (const TArray<FGuid>& WorkerGuids : Guids)
	{
		bool bOrdered = true;
		bool bValid = WorkerGuids.Num() == 0 || WorkerGuids[0].IsValid();
		for (int32 Index = 1; Index < WorkerGuids.Num(); ++Index)
		{
			bOrdered &= WorkerGuids[Index - 1] < WorkerGuids[Index];
			bValid &= WorkerGuids[Index].IsValid();
		}
		CHECK(bOrdered);
		CHECK(bValid);
		Unique.Append(WorkerGuids);
	}
	CHECK(Unique.Num() == NumWorkers * NumPerWorker);
}

#endif // WITH_LOW_LEVEL_TESTS
