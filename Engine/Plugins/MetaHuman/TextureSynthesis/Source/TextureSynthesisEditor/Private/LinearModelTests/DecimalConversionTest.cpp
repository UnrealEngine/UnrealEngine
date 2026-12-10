// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/UnrealMemory.h"
#include "LinearModel/DecimalConversion.h"
#include "Math/RandomStream.h"
#include "Misc/CString.h"

namespace UE::TextureSynthesis::LinearModel::Tests
{
namespace DecimalConversionTestPrivate
{
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** A text and the result of std::from_chars for it, as a double and as a float: the status, the characters read and the bits. */
struct FParseCase
{
	const ANSICHAR* Text;
	EParseStatus DoubleStatus;
	int32 DoubleLength;
	uint64 DoubleBits;
	EParseStatus FloatStatus;
	int32 FloatLength;
	uint32 FloatBits;
};

// The texts are the rounding boundaries of both types (ties between neighbors, one digit above or below a tie, the largest
// and the smallest values), the forms of the grammar, and the texts that end early or are not numbers.
const FParseCase DecimalCases[] = {
	{"0", EParseStatus::Ok, 1, 0x0000000000000000ull, EParseStatus::Ok, 1, 0x00000000u},
	{"-0", EParseStatus::Ok, 2, 0x8000000000000000ull, EParseStatus::Ok, 2, 0x80000000u},
	{"1", EParseStatus::Ok, 1, 0x3ff0000000000000ull, EParseStatus::Ok, 1, 0x3f800000u},
	{"-1.5", EParseStatus::Ok, 4, 0xbff8000000000000ull, EParseStatus::Ok, 4, 0xbfc00000u},
	{".5", EParseStatus::Ok, 2, 0x3fe0000000000000ull, EParseStatus::Ok, 2, 0x3f000000u},
	{"5.", EParseStatus::Ok, 2, 0x4014000000000000ull, EParseStatus::Ok, 2, 0x40a00000u},
	{"0.1", EParseStatus::Ok, 3, 0x3fb999999999999aull, EParseStatus::Ok, 3, 0x3dcccccdu},
	{"0.3", EParseStatus::Ok, 3, 0x3fd3333333333333ull, EParseStatus::Ok, 3, 0x3e99999au},
	{"123456789.123456789", EParseStatus::Ok, 19, 0x419d6f34547e6b75ull, EParseStatus::Ok, 19, 0x4ceb79a3u},
	{"1e22", EParseStatus::Ok, 4, 0x4480f0cf064dd592ull, EParseStatus::Ok, 4, 0x64078678u},
	{"1e23", EParseStatus::Ok, 4, 0x44b52d02c7e14af6ull, EParseStatus::Ok, 4, 0x65a96816u},
	{"8.5e-3", EParseStatus::Ok, 6, 0x3f816872b020c49cull, EParseStatus::Ok, 6, 0x3c0b4396u},
	{"9007199254740993", EParseStatus::Ok, 16, 0x4340000000000000ull, EParseStatus::Ok, 16, 0x5a000000u},
	{"9007199254740995", EParseStatus::Ok, 16, 0x4340000000000002ull, EParseStatus::Ok, 16, 0x5a000000u},
	{"1.7976931348623157e308", EParseStatus::Ok, 22, 0x7fefffffffffffffull, EParseStatus::OutOfRange, 22, 0x7f800000u},
	{"1.7976931348623159e308", EParseStatus::OutOfRange, 22, 0x7ff0000000000000ull, EParseStatus::OutOfRange, 22, 0x7f800000u},
	{"1.8e308", EParseStatus::OutOfRange, 7, 0x7ff0000000000000ull, EParseStatus::OutOfRange, 7, 0x7f800000u},
	{"4.9406564584124654e-324", EParseStatus::Ok, 23, 0x0000000000000001ull, EParseStatus::OutOfRange, 23, 0x00000000u},
	{"2.4703282292062327e-324", EParseStatus::OutOfRange, 23, 0x0000000000000000ull, EParseStatus::OutOfRange, 23, 0x00000000u},
	{"2.4703282292062328e-324", EParseStatus::Ok, 23, 0x0000000000000001ull, EParseStatus::OutOfRange, 23, 0x00000000u},
	{"2.2250738585072014e-308", EParseStatus::Ok, 23, 0x0010000000000000ull, EParseStatus::OutOfRange, 23, 0x00000000u},
	{"2.2250738585072011e-308", EParseStatus::Ok, 23, 0x000fffffffffffffull, EParseStatus::OutOfRange, 23, 0x00000000u},
	{"3.4028234663852886e38", EParseStatus::Ok, 21, 0x47efffffe0000000ull, EParseStatus::Ok, 21, 0x7f7fffffu},
	{"3.4028235677973366e38", EParseStatus::Ok, 21, 0x47effffff0000000ull, EParseStatus::Ok, 21, 0x7f7fffffu},
	{"1.17549435e-38", EParseStatus::Ok, 14, 0x380fffffff9fdba8ull, EParseStatus::Ok, 14, 0x00800000u},
	{"1.1754942e-38", EParseStatus::Ok, 13, 0x380fffffbb1dd6a1ull, EParseStatus::Ok, 13, 0x007fffffu},
	{"1.4012984643e-45", EParseStatus::Ok, 16, 0x369ffffffffd90e2ull, EParseStatus::Ok, 16, 0x00000001u},
	{"7.006492321624085e-46", EParseStatus::Ok, 21, 0x3690000000000000ull, EParseStatus::OutOfRange, 21, 0x00000000u},
	{"7.0064923216240854e-46", EParseStatus::Ok, 22, 0x3690000000000000ull, EParseStatus::Ok, 22, 0x00000001u},
	{"16777217", EParseStatus::Ok, 8, 0x4170000010000000ull, EParseStatus::Ok, 8, 0x4b800000u},
	{"16777219", EParseStatus::Ok, 8, 0x4170000030000000ull, EParseStatus::Ok, 8, 0x4b800002u},
	{"8388609.5", EParseStatus::Ok, 9, 0x4160000030000000ull, EParseStatus::Ok, 9, 0x4b000002u},
	{"1.00000005960464477539", EParseStatus::Ok, 22, 0x3ff0000010000000ull, EParseStatus::Ok, 22, 0x3f800000u},
	{"1.000000059604644775390625", EParseStatus::Ok, 26, 0x3ff0000010000000ull, EParseStatus::Ok, 26, 0x3f800000u},
	{"1.0000000596046447753906251", EParseStatus::Ok, 27, 0x3ff0000010000000ull, EParseStatus::Ok, 27, 0x3f800001u},
	{"0.5000000000000000555111512312578270211815834045410156250", EParseStatus::Ok, 57, 0x3fe0000000000000ull, EParseStatus::Ok, 57, 0x3f000000u},
	{"0.5000000000000000555111512312578270211815834045410156251", EParseStatus::Ok, 57, 0x3fe0000000000001ull, EParseStatus::Ok, 57, 0x3f000000u},
	{"12345678901234567890123", EParseStatus::Ok, 23, 0x4484ea15b273b38aull, EParseStatus::Ok, 23, 0x642750aeu},
	{"1e-999999", EParseStatus::OutOfRange, 9, 0x0000000000000000ull, EParseStatus::OutOfRange, 9, 0x00000000u},
	{"1e999999", EParseStatus::OutOfRange, 8, 0x7ff0000000000000ull, EParseStatus::OutOfRange, 8, 0x7f800000u},
	{"1e5", EParseStatus::Ok, 3, 0x40f86a0000000000ull, EParseStatus::Ok, 3, 0x47c35000u},
	{"1E-5", EParseStatus::Ok, 4, 0x3ee4f8b588e368f1ull, EParseStatus::Ok, 4, 0x3727c5acu},
	{"1.5E+3", EParseStatus::Ok, 6, 0x4097700000000000ull, EParseStatus::Ok, 6, 0x44bb8000u},
	{"1e", EParseStatus::Ok, 1, 0x3ff0000000000000ull, EParseStatus::Ok, 1, 0x3f800000u},
	{"1e+", EParseStatus::Ok, 1, 0x3ff0000000000000ull, EParseStatus::Ok, 1, 0x3f800000u},
	{"e5", EParseStatus::Invalid, 0, 0x0000000000000000ull, EParseStatus::Invalid, 0, 0x00000000u},
	{"", EParseStatus::Invalid, 0, 0x0000000000000000ull, EParseStatus::Invalid, 0, 0x00000000u},
	{"-", EParseStatus::Invalid, 0, 0x0000000000000000ull, EParseStatus::Invalid, 0, 0x00000000u},
	{".", EParseStatus::Invalid, 0, 0x0000000000000000ull, EParseStatus::Invalid, 0, 0x00000000u},
	{"1.5x", EParseStatus::Ok, 3, 0x3ff8000000000000ull, EParseStatus::Ok, 3, 0x3fc00000u},
	{"00012", EParseStatus::Ok, 5, 0x4028000000000000ull, EParseStatus::Ok, 5, 0x41400000u},
	{"0e999999", EParseStatus::Ok, 8, 0x0000000000000000ull, EParseStatus::Ok, 8, 0x00000000u},
	{"-0.000", EParseStatus::Ok, 6, 0x8000000000000000ull, EParseStatus::Ok, 6, 0x80000000u},
};

const ANSICHAR* StatusName(EParseStatus Status)
{
	return Status == EParseStatus::Ok ? "Ok" : (Status == EParseStatus::OutOfRange ? "OutOfRange" : "Invalid");
}

uint64 BitsOf(double Value)
{
	uint64 Bits = 0;
	FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
	return Bits;
}

uint32 BitsOf(float Value)
{
	uint32 Bits = 0;
	FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
	return Bits;
}

/** Checks the conversion of Text as a double and as a float. */
void CheckDecimal(FAutomationTestBase& Test, const FString& Label, const ANSICHAR* Text, const FParseCase& Expected)
{
	const int32 Length = FCStringAnsi::Strlen(Text);
	double DoubleValue = 0.0;
	const FParseResult AsDouble = ParseDouble(Text, Text + Length, EFloatTextFormat::Decimal, DoubleValue);
	Test.TestEqual(Label + TEXT(" as double: status"), FString(StatusName(AsDouble.Status)), FString(StatusName(Expected.DoubleStatus)));
	if (Expected.DoubleStatus != EParseStatus::Invalid)
	{
		Test.TestEqual(Label + TEXT(" as double: characters read"), static_cast<int32>(AsDouble.End - Text), Expected.DoubleLength);
	}
	if (Expected.DoubleStatus == EParseStatus::Ok && AsDouble.IsOk())
	{
		Test.TestEqual(Label + TEXT(" as double: bits"), BitsOf(DoubleValue), Expected.DoubleBits);
	}

	float FloatValue = 0.0f;
	const FParseResult AsFloat = ParseFloat(Text, Text + Length, EFloatTextFormat::Decimal, FloatValue);
	Test.TestEqual(Label + TEXT(" as float: status"), FString(StatusName(AsFloat.Status)), FString(StatusName(Expected.FloatStatus)));
	if (Expected.FloatStatus != EParseStatus::Invalid)
	{
		Test.TestEqual(Label + TEXT(" as float: characters read"), static_cast<int32>(AsFloat.End - Text), Expected.FloatLength);
	}
	if (Expected.FloatStatus == EParseStatus::Ok && AsFloat.IsOk())
	{
		Test.TestEqual(Label + TEXT(" as float: bits"), BitsOf(FloatValue), Expected.FloatBits);
	}
}

/** The double of a text that is long enough to need the big-integer path. */
void CheckLongDecimal(FAutomationTestBase& Test, const FString& Label, const FString& Text, EParseStatus ExpectedStatus, uint64 ExpectedBits)
{
	const FTCHARToUTF8 Utf8(*Text);
	double Value = 0.0;
	const FParseResult Result = ParseDouble(Utf8.Get(), Utf8.Get() + Utf8.Length(), EFloatTextFormat::Decimal, Value);
	Test.TestEqual(Label + TEXT(": status"), FString(StatusName(Result.Status)), FString(StatusName(ExpectedStatus)));
	Test.TestEqual(Label + TEXT(": characters read"), static_cast<int32>(Result.End - Utf8.Get()), Utf8.Length());
	if (Result.IsOk())
	{
		Test.TestEqual(Label + TEXT(": bits"), BitsOf(Value), ExpectedBits);
	}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDecimalConversionTableTest, "TextureSynthesis.Native.DecimalConversion.Table", DecimalConversionTestPrivate::TestFlags)
bool FDecimalConversionTableTest::RunTest(const FString& Parameters)
{
	using namespace DecimalConversionTestPrivate;

	for (const FParseCase& Case : DecimalCases)
	{
		CheckDecimal(*this, FString::Printf(TEXT("'%hs'"), Case.Text), Case.Text, Case);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDecimalConversionLongTest, "TextureSynthesis.Native.DecimalConversion.LongNumbers", DecimalConversionTestPrivate::TestFlags)
bool FDecimalConversionLongTest::RunTest(const FString& Parameters)
{
	using namespace DecimalConversionTestPrivate;

	const FString Zeros(FString::ChrN(900, TEXT('0')));
	// 1 + 2^-53 is the tie between 1 and the next double: it rounds to the even 1, and any digit below it rounds up.
	const FString Tie(TEXT("1.00000000000000011102230246251565404236316680908203125"));
	CheckLongDecimal(*this, TEXT("a tie"), Tie, EParseStatus::Ok, 0x3ff0000000000000ull);
	CheckLongDecimal(*this, TEXT("a tie with trailing zeros"), Tie + Zeros, EParseStatus::Ok, 0x3ff0000000000000ull);
	CheckLongDecimal(*this, TEXT("a tie with a digit beyond the kept digits"), Tie + Zeros + TEXT("1"), EParseStatus::Ok, 0x3ff0000000000001ull);
	CheckLongDecimal(*this, TEXT("1 with 900 fraction zeros"), TEXT("1.") + Zeros, EParseStatus::Ok, 0x3ff0000000000000ull);
	CheckLongDecimal(*this, TEXT("1 with a digit below the last bit"), TEXT("1.") + Zeros + TEXT("1"), EParseStatus::Ok, 0x3ff0000000000000ull);
	CheckLongDecimal(*this, TEXT("a number of 901 digits"), TEXT("1") + Zeros, EParseStatus::OutOfRange, 0);
	CheckLongDecimal(*this, TEXT("a fraction of 900 zeros and a digit"), TEXT("0.") + Zeros + TEXT("1"), EParseStatus::OutOfRange, 0);
	CheckLongDecimal(*this, TEXT("only zeros"), TEXT("0.") + Zeros, EParseStatus::Ok, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDecimalConversionRoundTripTest, "TextureSynthesis.Native.DecimalConversion.RoundTrip", DecimalConversionTestPrivate::TestFlags)
bool FDecimalConversionRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace DecimalConversionTestPrivate;

	// 17 significant digits identify a double, and 9 a float: printing and parsing a value must give the same bits.
	constexpr int32 NumValues = 20000;
	FRandomStream Random(0x5eed);
	int32 NumDoubleMismatches = 0;
	int32 NumFloatMismatches = 0;
	int32 NumHexMismatches = 0;
	for (int32 Index = 0; Index < NumValues; ++Index)
	{
		const uint64 DoubleBits = (static_cast<uint64>(Random.GetUnsignedInt()) << 32) | Random.GetUnsignedInt();
		double DoubleValue = 0.0;
		FMemory::Memcpy(&DoubleValue, &DoubleBits, sizeof(DoubleValue));
		if (FMath::IsFinite(DoubleValue))
		{
			ANSICHAR Text[64];
			FCStringAnsi::Snprintf(Text, UE_ARRAY_COUNT(Text), "%.17g", DoubleValue);
			double Parsed = 0.0;
			const FParseResult Result = ParseDouble(Text, Text + FCStringAnsi::Strlen(Text), EFloatTextFormat::Decimal, Parsed);
			NumDoubleMismatches += (Result.IsOk() && BitsOf(Parsed) == DoubleBits) ? 0 : 1;
		}

		const uint32 FloatBits = Random.GetUnsignedInt();
		float FloatValue = 0.0f;
		FMemory::Memcpy(&FloatValue, &FloatBits, sizeof(FloatValue));
		if (FMath::IsFinite(FloatValue))
		{
			ANSICHAR Text[64];
			FCStringAnsi::Snprintf(Text, UE_ARRAY_COUNT(Text), "%.9g", static_cast<double>(FloatValue));
			float Parsed = 0.0f;
			const FParseResult Result = ParseFloat(Text, Text + FCStringAnsi::Strlen(Text), EFloatTextFormat::Decimal, Parsed);
			NumFloatMismatches += (Result.IsOk() && BitsOf(Parsed) == FloatBits) ? 0 : 1;
		}

		// A hexadecimal number of at most 24 bits is exact in both types, so the double and the float are the same value.
		ANSICHAR Hex[64];
		FCStringAnsi::Snprintf(Hex, UE_ARRAY_COUNT(Hex), "%llxp%d", static_cast<unsigned long long>((FloatBits & 0x7FFFFFu) | 0x800000u), Random.RandRange(-100, 100));
		double AsDouble = 0.0;
		float AsFloat = 0.0f;
		const FParseResult DoubleResult = ParseDouble(Hex, Hex + FCStringAnsi::Strlen(Hex), EFloatTextFormat::Hexadecimal, AsDouble);
		const FParseResult FloatResult = ParseFloat(Hex, Hex + FCStringAnsi::Strlen(Hex), EFloatTextFormat::Hexadecimal, AsFloat);
		NumHexMismatches += (DoubleResult.IsOk() && FloatResult.IsOk() && BitsOf(static_cast<float>(AsDouble)) == BitsOf(AsFloat)) ? 0 : 1;
	}
	TestEqual(TEXT("Doubles that do not round trip"), NumDoubleMismatches, 0);
	TestEqual(TEXT("Floats that do not round trip"), NumFloatMismatches, 0);
	TestEqual(TEXT("Hexadecimal floats that differ between the double and the float"), NumHexMismatches, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDecimalConversionIntegerTest, "TextureSynthesis.Native.DecimalConversion.Integers", DecimalConversionTestPrivate::TestFlags)
bool FDecimalConversionIntegerTest::RunTest(const FString& Parameters)
{
	using namespace DecimalConversionTestPrivate;

	struct FIntegerCase
	{
		const ANSICHAR* Text;
		EParseStatus Status;
		int32 Length;
		int64 Value;
	};
	const FIntegerCase Cases[] = {
		{"0", EParseStatus::Ok, 1, 0},
		{"-0", EParseStatus::Ok, 2, 0},
		{"007x", EParseStatus::Ok, 3, 7},
		{"1.5", EParseStatus::Ok, 1, 1},
		{"9223372036854775807", EParseStatus::Ok, 19, MAX_int64},
		{"-9223372036854775808", EParseStatus::Ok, 20, MIN_int64},
		{"9223372036854775808", EParseStatus::OutOfRange, 19, 0},
		{"-9223372036854775809", EParseStatus::OutOfRange, 20, 0},
		{"99999999999999999999999", EParseStatus::OutOfRange, 23, 0},
		{"+1", EParseStatus::Invalid, 0, 0},
		{"-", EParseStatus::Invalid, 0, 0},
		{"", EParseStatus::Invalid, 0, 0},
	};
	for (const FIntegerCase& Case : Cases)
	{
		int64 Value = 0;
		const FParseResult Result = ParseInt64(Case.Text, Case.Text + FCStringAnsi::Strlen(Case.Text), Value);
		const FString Label = FString::Printf(TEXT("'%hs'"), Case.Text);
		TestEqual(Label + TEXT(": status"), FString(StatusName(Result.Status)), FString(StatusName(Case.Status)));
		if (Case.Status != EParseStatus::Invalid)
		{
			TestEqual(Label + TEXT(": characters read"), static_cast<int32>(Result.End - Case.Text), Case.Length);
		}
		if (Case.Status == EParseStatus::Ok)
		{
			TestEqual(Label + TEXT(": value"), Value, Case.Value);
		}
	}
	return true;
}
}

#endif
