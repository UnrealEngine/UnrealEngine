// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Misc/StringBuilder.h"
#include "Tests/TestHarnessAdapter.h"
#include "Misc/SecureHash.h"
#if WITH_LOW_LEVEL_TESTS
#include "TestCommon/Expectations.h"
#endif

TEST_CASE_NAMED(FGuidTest, "System::Core::Misc::Guid", "[ApplicationContextMask][SmokeFilter]")
{
	FGuid g = FGuid(0x8EB801A8, 0x42F24754, 0x935C9965, 0xC63C7A09);

	// string conversions
	TestEqual(TEXT("String conversion (Default) must return EGuidFormats::Digits string"), g.ToString(), g.ToString(EGuidFormats::Digits));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::Digits)"), g.ToString(EGuidFormats::Digits), TEXT("8EB801A842F24754935C9965C63C7A09"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::DigitsLower)"), g.ToString(EGuidFormats::DigitsLower), TEXT("8eb801a842f24754935c9965c63c7a09"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::DigitsWithHyphens)"), g.ToString(EGuidFormats::DigitsWithHyphens), TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::DigitsWithHyphensLower)"), g.ToString(EGuidFormats::DigitsWithHyphensLower), TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::DigitsWithHyphensInBraces)"), g.ToString(EGuidFormats::DigitsWithHyphensInBraces), TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::DigitsWithHyphensInParentheses)"), g.ToString(EGuidFormats::DigitsWithHyphensInParentheses), TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::HexValuesInBraces)"), g.ToString(EGuidFormats::HexValuesInBraces), TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::UniqueObjectGuid)"), g.ToString(EGuidFormats::UniqueObjectGuid), TEXT("8EB801A8-42F24754-935C9965-C63C7A09"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::Short)"), g.ToString(EGuidFormats::Short), TEXT("jrgBqELyR1STXJllxjx6CQ"));
	TestEqual<FString>(TEXT("String conversion (EGuidFormats::Base36Encoded)"), g.ToString(EGuidFormats::Base36Encoded), TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"));

	// AppendString must append to existing builder content (non-empty offset), and the
	// Ansi/Utf8/Wide builder overloads are exercised directly here (ToString only covers FString).
	{
		TAnsiStringBuilder<128> AnsiBuilder;
		AnsiBuilder << "PREFIX:";
		g.AppendString(AnsiBuilder, EGuidFormats::DigitsWithHyphens);
		TestEqual<FString>(TEXT("AppendString (Ansi) appends to existing content"), FString(AnsiBuilder.ToString()), TEXT("PREFIX:8EB801A8-42F2-4754-935C-9965C63C7A09"));

		TUtf8StringBuilder<128> Utf8Builder;
		Utf8Builder << "PREFIX:";
		g.AppendString(Utf8Builder, EGuidFormats::HexValuesInBraces);
		TestEqual<FString>(TEXT("AppendString (Utf8) appends to existing content"), FString(Utf8Builder.ToString()), TEXT("PREFIX:{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"));

		TStringBuilder<128> WideBuilder;
		WideBuilder << TEXT("PREFIX:");
		g.AppendString(WideBuilder, EGuidFormats::UniqueObjectGuid);
		TestEqual<FString>(TEXT("AppendString (Wide) appends to existing content"), FString(WideBuilder.ToString()), TEXT("PREFIX:8EB801A8-42F24754-935C9965-C63C7A09"));
	}

	// Edge values: all-zero and all-ones GUIDs across every format.
	{
		const FGuid Zero(0, 0, 0, 0);
		TestEqual<FString>(TEXT("Zero GUID (Digits)"), Zero.ToString(EGuidFormats::Digits), TEXT("00000000000000000000000000000000"));
		TestEqual<FString>(TEXT("Zero GUID (DigitsWithHyphens)"), Zero.ToString(EGuidFormats::DigitsWithHyphens), TEXT("00000000-0000-0000-0000-000000000000"));
		TestEqual<FString>(TEXT("Zero GUID (HexValuesInBraces)"), Zero.ToString(EGuidFormats::HexValuesInBraces), TEXT("{0x00000000,0x0000,0x0000,{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}}"));
		TestEqual<FString>(TEXT("Zero GUID (UniqueObjectGuid)"), Zero.ToString(EGuidFormats::UniqueObjectGuid), TEXT("00000000-00000000-00000000-00000000"));

		const FGuid Max(0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF);
		TestEqual<FString>(TEXT("Max GUID (Digits)"), Max.ToString(EGuidFormats::Digits), TEXT("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"));
		TestEqual<FString>(TEXT("Max GUID (DigitsLower)"), Max.ToString(EGuidFormats::DigitsLower), TEXT("ffffffffffffffffffffffffffffffff"));
		TestEqual<FString>(TEXT("Max GUID (DigitsWithHyphens)"), Max.ToString(EGuidFormats::DigitsWithHyphens), TEXT("FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF"));
		TestEqual<FString>(TEXT("Max GUID (HexValuesInBraces)"), Max.ToString(EGuidFormats::HexValuesInBraces), TEXT("{0xFFFFFFFF,0xFFFF,0xFFFF,{0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}}"));
	}

	// parsing valid strings (exact)
	FGuid g2_1;

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::Digits)"), FGuid::ParseExact(TEXT("8EB801A842F24754935C9965C63C7A09"), EGuidFormats::Digits, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::Digits)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsLower)"), FGuid::ParseExact(TEXT("8eb801a842f24754935c9965c63c7a09"), EGuidFormats::DigitsLower, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsLower)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphens)"), FGuid::ParseExact(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"), EGuidFormats::DigitsWithHyphens, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphens)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphensLower)"), FGuid::ParseExact(TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"), EGuidFormats::DigitsWithHyphensLower, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphensLower)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphensInBraces)"), FGuid::ParseExact(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"), EGuidFormats::DigitsWithHyphensInBraces, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphensInBraces)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphensInParentheses)"), FGuid::ParseExact(TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"), EGuidFormats::DigitsWithHyphensInParentheses, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::DigitsWithHyphensInParentheses)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::HexValuesInBraces)"), FGuid::ParseExact(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"), EGuidFormats::HexValuesInBraces, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::HexValuesInBraces)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::UniqueObjectGuid)"), FGuid::ParseExact(TEXT("8EB801A8-42F24754-935C9965-C63C7A09"), EGuidFormats::UniqueObjectGuid, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::UniqueObjectGuid)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::Short)"), FGuid::ParseExact(TEXT("jrgBqELyR1STXJllxjx6CQ"), EGuidFormats::Short, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::Short)"), g2_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (EGuidFormats::Base36Encoded)"), FGuid::ParseExact(TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"), EGuidFormats::Base36Encoded, g2_1));
	TestEqual(TEXT("Parsing valid strings must succeed (EGuidFormats::Base36Encoded)"), g2_1, g);

	// parsing invalid strings (exact)
	FGuid g2_2;

	TestFalse(TEXT("Parsing invalid Digits must fail (wrong length)"), FGuid::ParseExact(TEXT("8EB801A842F24754935C9965C63C7A0"), EGuidFormats::Digits, g2_2));
	TestFalse(TEXT("Parsing invalid Digits must fail (non-hex char)"), FGuid::ParseExact(TEXT("8EB801A842F24754935C9965C63C7AZZ"), EGuidFormats::Digits, g2_2));
	TestFalse(TEXT("Parsing invalid DigitsWithHyphens must fail (wrong length)"), FGuid::ParseExact(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A0"), EGuidFormats::DigitsWithHyphens, g2_2));
	TestFalse(TEXT("Parsing invalid DigitsWithHyphens must fail (missing hyphen)"), FGuid::ParseExact(TEXT("8EB801A8X42F2-4754-935C-9965C63C7A09"), EGuidFormats::DigitsWithHyphens, g2_2));
	TestFalse(TEXT("Parsing invalid DigitsWithHyphensInBraces must fail (wrong length)"), FGuid::ParseExact(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A0}"), EGuidFormats::DigitsWithHyphensInBraces, g2_2));
	TestFalse(TEXT("Parsing invalid DigitsWithHyphensInBraces must fail (missing brace)"), FGuid::ParseExact(TEXT("X8EB801A8-42F2-4754-935C-9965C63C7A09}"), EGuidFormats::DigitsWithHyphensInBraces, g2_2));
	TestFalse(TEXT("Parsing invalid DigitsWithHyphensInParentheses must fail (missing paren)"), FGuid::ParseExact(TEXT("X8EB801A8-42F2-4754-935C-9965C63C7A09)"), EGuidFormats::DigitsWithHyphensInParentheses, g2_2));
	TestFalse(TEXT("Parsing invalid HexValuesInBraces must fail (wrong length)"), FGuid::ParseExact(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}"), EGuidFormats::HexValuesInBraces, g2_2));
	TestFalse(TEXT("Parsing invalid UniqueObjectGuid must fail (wrong length)"), FGuid::ParseExact(TEXT("8EB801A8-42F24754-935C9965-C63C7A0"), EGuidFormats::UniqueObjectGuid, g2_2));
	TestFalse(TEXT("Parsing invalid Short must fail (wrong length)"), FGuid::ParseExact(TEXT("jrgBqELyR1STXJllxjx6C"), EGuidFormats::Short, g2_2));
	TestFalse(TEXT("Parsing invalid Base36Encoded must fail (wrong length)"), FGuid::ParseExact(TEXT("8G6AE9Y611ZZEZH170EF9Y6F"), EGuidFormats::Base36Encoded, g2_2));
	TestFalse(TEXT("Parsing empty string must fail"), FGuid::ParseExact(TEXT(""), EGuidFormats::Digits, g2_2));

	// parsing valid strings (automatic)
	FGuid g3_1;

	TestTrue(TEXT("Parsing valid strings must succeed (8EB801A842F24754935C9965C63C7A09)"), FGuid::Parse(TEXT("8EB801A842F24754935C9965C63C7A09"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (8EB801A842F24754935C9965C63C7A09)"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (8eb801a842f24754935c9965c63c7a09)"), FGuid::Parse(TEXT("8eb801a842f24754935c9965c63c7a09"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (8eb801a842f24754935c9965c63c7a09)"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (8EB801A8-42F2-4754-935C-9965C63C7A09)"), FGuid::Parse(TEXT("8EB801A8-42F2-4754-935C-9965C63C7A09"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (8EB801A8-42F2-4754-935C-9965C63C7A09)"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (8eb801a8-42f2-4754-935c-9965c63c7a09)"), FGuid::Parse(TEXT("8eb801a8-42f2-4754-935c-9965c63c7a09"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (8eb801a8-42f2-4754-935c-9965c63c7a09)"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed ({8EB801A8-42F2-4754-935C-9965C63C7A09})"), FGuid::Parse(TEXT("{8EB801A8-42F2-4754-935C-9965C63C7A09}"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed ({8EB801A8-42F2-4754-935C-9965C63C7A09})"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed ((8EB801A8-42F2-4754-935C-9965C63C7A09))"), FGuid::Parse(TEXT("(8EB801A8-42F2-4754-935C-9965C63C7A09)"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed ((8EB801A8-42F2-4754-935C-9965C63C7A09))"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed ({0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}})"), FGuid::Parse(TEXT("{0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}}"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed ({0x8EB801A8,0x42F2,0x4754,{0x93,0x5C,0x99,0x65,0xC6,0x3C,0x7A,0x09}})"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (8EB801A8-42F24754-935C9965-C63C7A09)"), FGuid::Parse(TEXT("8EB801A8-42F24754-935C9965-C63C7A09"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (8EB801A8-42F24754-935C9965-C63C7A09)"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (jrgBqELyR1STXJllxjx6CQ)"), FGuid::Parse(TEXT("jrgBqELyR1STXJllxjx6CQ"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (jrgBqELyR1STXJllxjx6CQ)"), g3_1, g);

	TestTrue(TEXT("Parsing valid strings must succeed (8G6AE9Y611ZZEZH170EF9Y6FD)"), FGuid::Parse(TEXT("8G6AE9Y611ZZEZH170EF9Y6FD"), g3_1));
	TestEqual(TEXT("Parsing valid strings must succeed (8G6AE9Y611ZZEZH170EF9Y6FD)"), g3_1, g);

	// parsing invalid strings (automatic)
	FGuid g3_2;

	TestFalse(TEXT("Parsing invalid strings must fail (empty)"), FGuid::Parse(TEXT(""), g3_2));
	TestFalse(TEXT("Parsing invalid strings must fail (non-hex chars)"), FGuid::Parse(TEXT("ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ"), g3_2));
	TestFalse(TEXT("Parsing invalid strings must fail (unsupported length)"), FGuid::Parse(TEXT("8EB801A842F2"), g3_2));

	// GUID validation
	FGuid g4_1 = FGuid::NewGuid();

	TestTrue(TEXT("New GUIDs must be valid"), g4_1.IsValid());

	g4_1.Invalidate();

	CHECK_FALSE_MESSAGE(TEXT("Invalidated GUIDs must be invalid"), g4_1.IsValid());

	// GUID creation from MD5 hash
	FMD5 MD5;
	ANSICHAR String[] = "Construct Guid from MD5 hash";
	MD5.Update((uint8*)String, sizeof(String) - 1);
	FMD5Hash Hash;
	Hash.Set(MD5);
	TestTrue(TEXT("Expected hash must match"), LexToString(Hash) == TEXT("e500d989a5db77bc696e79ee785f4a69"));

	FGuid g5_1(MD5HashToGuid(Hash));
	TestTrue(TEXT("Constructing from MD5 hash must be valid"), g5_1.ToString() == TEXT("89d900e5bc77dba5ee796e69694a5f78"));

	// GUID combines
	const FGuid g6_0;
	const FGuid g6_1(TEXT("e500d989a5db77bc696e79ee785f4a69"));
	const FGuid g6_2(TEXT("89d900e5bc77dba5ee796e69694a5f78"));
	const FGuid g6_3(TEXT("43be1e3368afb993e98aaa574a6d550f"));

	TestTrue(TEXT("Combining 2 GUIDs"), FGuid::Combine(g6_1, g6_2) == g6_3);
	TestTrue(TEXT("Combining 2 invalid GUIDs"), !FGuid::CombineValid(g6_0, g6_0).IsValid());
	TestTrue(TEXT("Combining 1 valid GUID and 1 invalid GUID"), FGuid::CombineValid(g6_1, g6_0) == g6_1);
	TestTrue(TEXT("Combining 1 invalid GUID and 1 valid GUID"), FGuid::CombineValid(g6_0, g6_1) == g6_1);
	TestTrue(TEXT("Combining 2 valid GUIDs "), FGuid::CombineValid(g6_1, g6_2) == g6_3);
}

#endif //WITH_TESTS
