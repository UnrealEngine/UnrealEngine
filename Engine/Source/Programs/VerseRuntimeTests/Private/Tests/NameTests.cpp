// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "VerseVM/VVMNames.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

BEGIN_DEFINE_SPEC(FVerseVMNameTestFixture,
	"VerseVMName",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMNameTestFixture)

// Renders a name for a failure message, escaping anything that would not survive being printed. The
// exhaustive byte tests below cover values that are not printable, or not valid UTF-8 on their own.
static FString EscapeForMessage(FUtf8StringView Name)
{
	FString Escaped;
	for (UTF8CHAR Char : Name)
	{
		const uint8 Byte = static_cast<uint8>(Char);
		if (Byte < 0x20 || Byte >= 0x7f)
		{
			Escaped += FString::Printf(TEXT("\\x%02x"), Byte);
		}
		else
		{
			Escaped.AppendChar(static_cast<TCHAR>(Byte));
		}
	}
	return Escaped;
}

// Name comparisons are case sensitive, because case is part of what the mangling encodes. TestEqual on
// strings is not, so these go through TestTrue and report both sides themselves.
static void TestNameEqual(FAutomationTestBase& Test, const TCHAR* What, FUtf8StringView Actual, FUtf8StringView Expected)
{
	Test.TestTrue(
		FString::Printf(TEXT("%s: got '%s', expected '%s'"), What, *EscapeForMessage(Actual), *EscapeForMessage(Expected)),
		Actual.Equals(Expected, ESearchCase::CaseSensitive));
}

static void TestNameEqual(FAutomationTestBase& Test, const TCHAR* What, FStringView Actual, FStringView Expected)
{
	Test.TestTrue(
		FString::Printf(TEXT("%s: got '%s', expected '%s'"), What, *FString(Actual), *FString(Expected)),
		Actual.Equals(Expected, ESearchCase::CaseSensitive));
}

static void TestEncodingRoundTrip(FAutomationTestBase& Test, FStringView Original)
{
	const FString Encoded = ::Verse::Names::Private::EncodeName(Original);
	const FString Decoded = ::Verse::Names::Private::DecodeName(Encoded);
	TestNameEqual(Test, TEXT("EncodeName then DecodeName"), FStringView(Decoded), Original);
}

static void TestEncodingRoundTrip(FAutomationTestBase& Test, FUtf8StringView Original)
{
	const FUtf8String Encoded = ::Verse::Names::Private::EncodeName(Original);
	const FUtf8String Decoded = ::Verse::Names::Private::DecodeName(Encoded);
	TestNameEqual(Test, TEXT("EncodeName then DecodeName"), FUtf8StringView(Decoded), Original);
	TestEncodingRoundTrip(Test, FString(Original));
}

static void TestDecodeRoundTrip(FAutomationTestBase& Test, FStringView Original)
{
	const FString Decoded = ::Verse::Names::Private::DecodeName(Original);
	const FString Encoded = ::Verse::Names::Private::EncodeName(Decoded);
	TestNameEqual(Test, TEXT("DecodeName then EncodeName"), FStringView(Encoded), Original);
}

static void TestDecodeRoundTrip(FAutomationTestBase& Test, FUtf8StringView Original, bool bTestFString = true)
{
	const FUtf8String Decoded = ::Verse::Names::Private::DecodeName(Original);
	const FUtf8String Encoded = ::Verse::Names::Private::EncodeName(Decoded);
	TestNameEqual(Test, TEXT("DecodeName then EncodeName"), FUtf8StringView(Encoded), Original);
	if (bTestFString)
	{
		TestDecodeRoundTrip(Test, FString(Original));
	}
}

void FVerseVMNameTestFixture::Define()
{
	using namespace Verse;
	using namespace UE;

	Describe("Name Encode/Decode", [this]() {
		It("Encode/Decode", [this]() {
			// Exhaustively test that every UTF8 codepoint round trips through the encoder.
			for (uint8_t CharIndex = 0; CharIndex < UINT8_MAX; ++CharIndex)
			{
				UTF8CHAR Char = (UTF8CHAR)CharIndex;
				TestEncodingRoundTrip(*this, FUtf8StringView(&Char, 1));
			}

			// Test that the multi-character sequences that turn into a single escape code round-trip correctly.
			TestEncodingRoundTrip(*this, UTF8TEXTVIEW("->"));
			TestEncodingRoundTrip(*this, UTF8TEXTVIEW("[]"));

			// Test a complicated decorated function name round-trips through the encoder.
			TestEncodingRoundTrip(*this, UTF8TEXTVIEW("MyFunction(:?(tuple(int,int)->my_type),:[]int)"));

			// Test that the various escape codes round-trip through decoder.
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_00ZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_ffZZZ"), false); // no FString test due to invalid UTF8 data
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ__ZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_KZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_LZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_MZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_NZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_PZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_QZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_RZZZ"));
			TestDecodeRoundTrip(*this, UTF8TEXTVIEW("ZZZ_TZZZ"));

			// Test that uppercase hexadecimal escapes are round-tripped modulo hexit case.
			TestNameEqual(*this, TEXT("uppercase hexits"),
				FUtf8StringView(Names::Private::EncodeName(Names::Private::DecodeName(UTF8TEXTVIEW("ZZZ_ABZZZ")))), UTF8TEXTVIEW("ZZZ_abZZZ"));
			TestNameEqual(*this, TEXT("mixed hexits, upper first"),
				FUtf8StringView(Names::Private::EncodeName(Names::Private::DecodeName(UTF8TEXTVIEW("ZZZ_AbZZZ")))), UTF8TEXTVIEW("ZZZ_abZZZ"));
			TestNameEqual(*this, TEXT("mixed hexits, lower first"),
				FUtf8StringView(Names::Private::EncodeName(Names::Private::DecodeName(UTF8TEXTVIEW("ZZZ_aBZZZ")))), UTF8TEXTVIEW("ZZZ_abZZZ"));

			// Test that some invalid encoded strings are handled gracefully by the decoder.
			TestNameEqual(*this, TEXT("not enough hexits, invalid first"), FUtf8StringView(Names::Private::DecodeName(UTF8TEXTVIEW("_Z"))), UTF8TEXTVIEW("_Z"));
			TestNameEqual(*this, TEXT("not enough hexits"), FUtf8StringView(Names::Private::DecodeName(UTF8TEXTVIEW("_0"))), UTF8TEXTVIEW("_0"));
			TestNameEqual(*this, TEXT("invalid first hexit"), FUtf8StringView(Names::Private::DecodeName(UTF8TEXTVIEW("_Z0"))), UTF8TEXTVIEW("_Z0"));
			TestNameEqual(*this, TEXT("invalid second hexit"), FUtf8StringView(Names::Private::DecodeName(UTF8TEXTVIEW("_0Z"))), UTF8TEXTVIEW("_0Z"));
			TestNameEqual(*this, TEXT("trailing escape"), FUtf8StringView(Names::Private::DecodeName(UTF8TEXTVIEW("_"))), UTF8TEXTVIEW("_"));
		});
	});

	Describe("Qualifiers", [this]() {
		It("splits a qualified name into its qualifier, its name, and its scope path", [this]() {
			const FUtf8StringView Qualifier = UTF8TEXTVIEW("(/Verse.org/Tests/Lib:)");
			const FUtf8StringView Name = UTF8TEXTVIEW("f(:int)");
			const FUtf8String Qualified = FUtf8String(Qualifier) + FUtf8String(Name);

			TestEqual(TEXT("GetQualifierLength"), Names::GetQualifierLength(Qualified), Qualifier.Len());
			TestNameEqual(*this, TEXT("GetQualifier"), Names::GetQualifier(Qualified), Qualifier);
			TestNameEqual(*this, TEXT("RemoveQualifier"), Names::RemoveQualifier(FUtf8StringView(Qualified)), Name);
			TestNameEqual(*this, TEXT("GetScopePath"), Names::GetScopePath(Qualified), UTF8TEXTVIEW("/Verse.org/Tests/Lib"));
		});

		It("names no scope for an unqualified name", [this]() {
			// Only GetScopePath is asked here: the qualifier functions require a fully qualified name,
			// which neither of these is.
			TestNameEqual(*this, TEXT("with a parameter list"), Names::GetScopePath(UTF8TEXTVIEW("f(:int)")), UTF8TEXTVIEW(""));
			TestNameEqual(*this, TEXT("without one"), Names::GetScopePath(UTF8TEXTVIEW("f")), UTF8TEXTVIEW(""));
		});

		It("treats a TCHAR name the same as a UTF8 one", [this]() {
			TestEqual(TEXT("GetQualifierLength"), Names::GetQualifierLength(TEXTVIEW("(/A:)f")), 5);
			TestNameEqual(*this, TEXT("RemoveQualifier"), Names::RemoveQualifier(TEXTVIEW("(/A:)f")), TEXTVIEW("f"));
			TestEqual(TEXT("GetQualifierLength, unqualified"), Names::GetQualifierLength(TEXTVIEW("f")), 0);
			TestNameEqual(*this, TEXT("RemoveQualifier, unqualified"), Names::RemoveQualifier(TEXTVIEW("f")), TEXTVIEW("f"));
		});

		It("names no scope for a malformed qualifier", [this]() {
			// None of these carry a well formed "(" + scope path + ":)", and none may read past the end
			// of the name.
			TestNameEqual(*this, TEXT("empty"), Names::GetScopePath(UTF8TEXTVIEW("")), UTF8TEXTVIEW(""));
			TestNameEqual(*this, TEXT("unterminated qualifier"), Names::GetScopePath(UTF8TEXTVIEW("(")), UTF8TEXTVIEW(""));
			TestNameEqual(*this, TEXT("qualifier alone"), Names::GetScopePath(UTF8TEXTVIEW("(:)")), UTF8TEXTVIEW(""));
			TestNameEqual(*this, TEXT("empty scope"), Names::GetScopePath(UTF8TEXTVIEW("(:)f")), UTF8TEXTVIEW(""));
			TestNameEqual(*this, TEXT("close only"), Names::GetScopePath(UTF8TEXTVIEW(")")), UTF8TEXTVIEW(""));

			// A qualifier has to end ":)", not merely ")".
			TestNameEqual(*this, TEXT("no colon"), Names::GetScopePath(UTF8TEXTVIEW("(/A)f")), UTF8TEXTVIEW(""));
			TestNameEqual(*this, TEXT("no colon, empty scope"), Names::GetScopePath(UTF8TEXTVIEW("()f")), UTF8TEXTVIEW(""));
		});

		It("inverts GetDecoratedName", [this]() {
			const FUtf8StringView Path = UTF8TEXTVIEW("/Verse.org/Tests/Lib");
			const FUtf8StringView Name = UTF8TEXTVIEW("f(:int,:?int)");
			const TUtf8StringBuilder<Names::DefaultNameLength> Decorated = Names::GetDecoratedName(Path, Name);

			TestNameEqual(*this, TEXT("GetScopePath"), Names::GetScopePath(Decorated.ToView()), Path);
			TestNameEqual(*this, TEXT("RemoveQualifier"), Names::RemoveQualifier(Decorated.ToView()), Name);
		});
	});
}
#endif
