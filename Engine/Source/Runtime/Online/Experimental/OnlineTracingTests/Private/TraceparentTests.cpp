// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/UnrealMemory.h"
#include "Math/RandomStream.h"
#include "Misc/Parse.h"
#include "Misc/StringBuilder.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/TraceIds.h"
#include "Online/Trace/Traceparent.h"
#include "TestHarness.h"
#include "Templates/Tuple.h"
#include "TraceTestValues.h"

namespace UE::Online::Trace
{

namespace TraceparentTests
{

const TCHAR* const ExampleTraceIdHex = TEXT("4bf92f3577b34da6a3ce929d0e0e4736");
const TCHAR* const ExampleSpanIdHex = TEXT("00f067aa0ba902b7");
const TCHAR* const ExampleSampled = TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01");
const TCHAR* const ExampleUnsampled = TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-00");

constexpr int32 Version00Length = 55;

FString MakeValue(const TCHAR* Version, const TCHAR* TraceIdHex, const TCHAR* SpanIdHex, const TCHAR* Flags, const TCHAR* Trailing = TEXT(""))
{
	return FString::Printf(TEXT("%s-%s-%s-%s%s"), Version, TraceIdHex, SpanIdHex, Flags, Trailing);
}

FString FormatToString(const FSpanContext& Context)
{
	TStringBuilder<64> Builder;
	FormatTraceparent(Context, Builder);
	return FString(Builder.ToView());
}

const EPeerTrust BothTrusts[] = { EPeerTrust::Trusted, EPeerTrust::Untrusted };

/** Value with NUL and tab escaped, for failure output: a raw NUL would cut the printed value short. */
FString Describe(const FStringView Value)
{
	FString Out;
	for (const TCHAR Char : Value)
	{
		if (Char == TEXT('\0'))
		{
			Out += TEXT("\\0");
		}
		else if (Char == TEXT('\t'))
		{
			Out += TEXT("\\t");
		}
		else
		{
			Out.AppendChar(Char);
		}
	}
	return Out;
}

void CheckRejected(const FStringView Value)
{
	CAPTURE(Value);
	for (const EPeerTrust PeerTrust : BothTrusts)
	{
		const FSpanContext Context = ParseTraceparent(Value, PeerTrust);
		CHECK(Context == FSpanContext());
		CHECK_FALSE(Context.IsValid());
		CHECK_FALSE(Context.IsSampled());
		CHECK_FALSE(Context.IsRemote());
	}
}

void CheckAcceptedAsExample(const FStringView Value, const bool bExpectSampled)
{
	CAPTURE(Value);
	for (const EPeerTrust PeerTrust : BothTrusts)
	{
		const FSpanContext Context = ParseTraceparent(Value, PeerTrust);
		CHECK(Context.IsValid());
		CHECK(Context.IsRemote());
		CHECK(Context.IsFromUntrustedPeer() == (PeerTrust == EPeerTrust::Untrusted));
		// An untrusted peer's sampled flag is dropped: the receiver decides.
		CHECK(Context.IsSampled() == (bExpectSampled && PeerTrust == EPeerTrust::Trusted));
		CHECK(Context.GetTraceId() == TestValues::MakeExampleTraceId());
		CHECK(Context.GetSpanId() == TestValues::MakeExampleSpanId());
	}
}

} // TraceparentTests

using namespace TraceparentTests;

TEST_CASE("FormatTraceparent - writes version 00, lowercase ids and flags", "[OnlineTracing][Traceparent]")
{
	SECTION("Sampled.")
	{
		const FString Value = FormatToString(TestValues::MakeExampleContext(ETraceFlags::Sampled));
		CAPTURE(Value);
		CHECK(Value.Len() == Version00Length);
		CHECK(Value.Equals(ExampleSampled, ESearchCase::CaseSensitive));
	}

	SECTION("Not sampled.")
	{
		const FString Value = FormatToString(TestValues::MakeExampleContext(ETraceFlags::None));
		CAPTURE(Value);
		CHECK(Value.Len() == Version00Length);
		CHECK(Value.Equals(ExampleUnsampled, ESearchCase::CaseSensitive));
	}

	SECTION("Ids with high nibbles are written in lowercase.")
	{
		uint8 TraceIdBytes[FTraceId::NumBytes];
		FMemory::Memset(TraceIdBytes, 0xAF, FTraceId::NumBytes);
		uint8 SpanIdBytes[FSpanId::NumBytes];
		FMemory::Memset(SpanIdBytes, 0xFC, FSpanId::NumBytes);

		const FString Value = FormatToString(FSpanContext(FTraceId(TraceIdBytes), FSpanId(SpanIdBytes), ETraceFlags::Sampled));
		CAPTURE(Value);
		CHECK(Value.Equals(TEXT("00-afafafafafafafafafafafafafafafaf-fcfcfcfcfcfcfcfc-01"), ESearchCase::CaseSensitive));
	}
}

TEST_CASE("FormatTraceparent - writes only the sampled bit", "[OnlineTracing][Traceparent]")
{
	const FString AllBits = FormatToString(TestValues::MakeExampleContext(static_cast<ETraceFlags>(0xFF)));
	CAPTURE(AllBits);
	CHECK(AllBits.Equals(ExampleSampled, ESearchCase::CaseSensitive));

	const FString UnknownBitsOnly = FormatToString(TestValues::MakeExampleContext(static_cast<ETraceFlags>(0xFE)));
	CAPTURE(UnknownBitsOnly);
	CHECK(UnknownBitsOnly.Equals(ExampleUnsampled, ESearchCase::CaseSensitive));
}

TEST_CASE("FormatTraceparent - appends to what the builder already holds", "[OnlineTracing][Traceparent]")
{
	TStringBuilder<128> Builder;
	Builder << TEXT("traceparent=");
	FormatTraceparent(TestValues::MakeExampleContext(ETraceFlags::Sampled), Builder);

	const FString Value(Builder.ToView());
	CAPTURE(Value);
	CHECK(Value.Equals(FString(TEXT("traceparent=")) + ExampleSampled, ESearchCase::CaseSensitive));
}

TEST_CASE("FormatTraceparent - an invalid context writes nothing", "[OnlineTracing][Traceparent]")
{
	TStringBuilder<64> Builder;
	Builder << TEXT("x");

	FormatTraceparent(FSpanContext(), Builder);
	FormatTraceparent(FSpanContext(FTraceId(), TestValues::MakeExampleSpanId(), ETraceFlags::Sampled), Builder);
	FormatTraceparent(FSpanContext(TestValues::MakeExampleTraceId(), FSpanId(), ETraceFlags::Sampled), Builder);

	CHECK(Builder.Len() == 1);
}

TEST_CASE("ParseTraceparent - accepts the W3C example and marks it remote", "[OnlineTracing][Traceparent]")
{
	CheckAcceptedAsExample(ExampleSampled, true);
	CheckAcceptedAsExample(ExampleUnsampled, false);
}

TEST_CASE("ParseTraceparent - the context records whether the peer is trusted", "[OnlineTracing][Traceparent]")
{
	const FSpanContext FromTrusted = ParseTraceparent(ExampleSampled, EPeerTrust::Trusted);
	REQUIRE(FromTrusted.IsValid());
	CHECK(FromTrusted.IsRemote());
	CHECK_FALSE(FromTrusted.IsFromUntrustedPeer());
	CHECK(FromTrusted.IsSampled());

	const FSpanContext FromUntrusted = ParseTraceparent(ExampleSampled, EPeerTrust::Untrusted);
	REQUIRE(FromUntrusted.IsValid());
	CHECK(FromUntrusted.IsRemote());
	CHECK(FromUntrusted.IsFromUntrustedPeer());
	CHECK_FALSE(FromUntrusted.IsSampled());

	CHECK(FromTrusted.GetTraceId() == FromUntrusted.GetTraceId());
	CHECK(FromTrusted.GetSpanId() == FromUntrusted.GetSpanId());
	CHECK(FromTrusted != FromUntrusted);
}

TEST_CASE("ParseTraceparent - an untrusted peer's request to sample is not passed on", "[OnlineTracing][Traceparent]")
{
	// A client asks for sampling; a server passing its context on must not turn that into a trusted decision.
	const FSpanContext FromClient = ParseTraceparent(ExampleSampled, EPeerTrust::Untrusted);
	REQUIRE(FromClient.IsValid());
	CHECK(FormatToString(FromClient).Equals(ExampleUnsampled, ESearchCase::CaseSensitive));

	const FSpanContext AtService = ParseTraceparent(FormatToString(FromClient), EPeerTrust::Trusted);
	REQUIRE(AtService.IsValid());
	CHECK_FALSE(AtService.IsSampled());
	CHECK(AtService.GetTraceId() == FromClient.GetTraceId());
}

TEST_CASE("ParseTraceparent - round trips with FormatTraceparent", "[OnlineTracing][Traceparent]")
{
	SECTION("Format, parse, format gives the same text and ids.")
	{
		for (const ETraceFlags Flags : { ETraceFlags::Sampled, ETraceFlags::None })
		{
			const FSpanContext Original = TestValues::MakeExampleContext(Flags);
			const FString Text = FormatToString(Original);
			CAPTURE(Text);

			const FSpanContext Parsed = ParseTraceparent(Text, EPeerTrust::Trusted);
			REQUIRE(Parsed.IsValid());
			CHECK(Parsed.GetTraceId() == Original.GetTraceId());
			CHECK(Parsed.GetSpanId() == Original.GetSpanId());
			CHECK(Parsed.IsSampled() == Original.IsSampled());
			CHECK(Parsed.IsRemote());
			CHECK_FALSE(Original.IsRemote());

			const FString Reformatted = FormatToString(Parsed);
			CHECK(Reformatted.Equals(Text, ESearchCase::CaseSensitive));
		}
	}

	SECTION("Parse, format gives back canonical input.")
	{
		const TCHAR* const Canonical[] =
		{
			ExampleSampled,
			ExampleUnsampled,
			TEXT("00-0af7651916cd43dd8448eb211c80319c-b7ad6b7169203331-01"),
			TEXT("00-00000000000000000000000000000001-0000000000000001-00"),
			TEXT("00-ffffffffffffffffffffffffffffffff-ffffffffffffffff-01"),
		};
		for (const TCHAR* const Input : Canonical)
		{
			CAPTURE(Input);
			const FSpanContext Parsed = ParseTraceparent(Input, EPeerTrust::Trusted);
			REQUIRE(Parsed.IsValid());
			CHECK(FormatToString(Parsed).Equals(Input, ESearchCase::CaseSensitive));
		}
	}

	SECTION("A higher version is written back as version 00 without its trailing data.")
	{
		const FSpanContext Parsed = ParseTraceparent(MakeValue(TEXT("cc"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), TEXT("-extra")), EPeerTrust::Trusted);
		REQUIRE(Parsed.IsValid());
		CHECK(FormatToString(Parsed).Equals(ExampleSampled, ESearchCase::CaseSensitive));
	}
}

TEST_CASE("ParseTraceparent - accepts versions 00 to fe and rejects ff", "[OnlineTracing][Traceparent]")
{
	const TCHAR* const AcceptedVersions[] = { TEXT("00"), TEXT("01"), TEXT("09"), TEXT("0a"), TEXT("7f"), TEXT("cc"), TEXT("ef"), TEXT("fe") };
	for (const TCHAR* const Version : AcceptedVersions)
	{
		CheckAcceptedAsExample(MakeValue(Version, ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01")), true);
	}

	CheckRejected(MakeValue(TEXT("ff"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01")));
	CheckRejected(MakeValue(TEXT("ff"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("00")));
	CheckRejected(MakeValue(TEXT("ff"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), TEXT("-extra")));
}

TEST_CASE("ParseTraceparent - rejects an all-zero trace id or span id", "[OnlineTracing][Traceparent]")
{
	const TCHAR* const ZeroTraceId = TEXT("00000000000000000000000000000000");
	const TCHAR* const ZeroSpanId = TEXT("0000000000000000");

	CheckRejected(MakeValue(TEXT("00"), ZeroTraceId, ExampleSpanIdHex, TEXT("01")));
	CheckRejected(MakeValue(TEXT("00"), ExampleTraceIdHex, ZeroSpanId, TEXT("01")));
	CheckRejected(MakeValue(TEXT("00"), ZeroTraceId, ZeroSpanId, TEXT("00")));
	CheckRejected(MakeValue(TEXT("01"), ZeroTraceId, ExampleSpanIdHex, TEXT("01"), TEXT("-extra")));
	CheckRejected(MakeValue(TEXT("01"), ExampleTraceIdHex, ZeroSpanId, TEXT("01"), TEXT("-extra")));
}

TEST_CASE("ParseTraceparent - rejects uppercase hex in every field", "[OnlineTracing][Traceparent]")
{
	// Each uppercase value is rejected and the same value in lowercase is accepted, so the rejection is about case alone.
	const TTuple<FString, FString> UpperAndLower[] =
	{
		{ TEXT("00-4BF92F3577B34DA6A3CE929D0E0E4736-00F067AA0BA902B7-01"), ExampleSampled },
		{ MakeValue(TEXT("00"), TEXT("4bf92f3577b34da6a3ce929d0e0e473F"), ExampleSpanIdHex, TEXT("01")), MakeValue(TEXT("00"), TEXT("4bf92f3577b34da6a3ce929d0e0e473f"), ExampleSpanIdHex, TEXT("01")) },
		{ MakeValue(TEXT("00"), TEXT("Abf92f3577b34da6a3ce929d0e0e4736"), ExampleSpanIdHex, TEXT("01")), MakeValue(TEXT("00"), TEXT("abf92f3577b34da6a3ce929d0e0e4736"), ExampleSpanIdHex, TEXT("01")) },
		{ MakeValue(TEXT("00"), ExampleTraceIdHex, TEXT("00f067aa0bA902b7"), TEXT("01")), MakeValue(TEXT("00"), ExampleTraceIdHex, TEXT("00f067aa0ba902b7"), TEXT("01")) },
		{ MakeValue(TEXT("00"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("0B")), MakeValue(TEXT("00"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("0b")) },
		{ MakeValue(TEXT("0A"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01")), MakeValue(TEXT("0a"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01")) },
		{ MakeValue(TEXT("FE"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01")), MakeValue(TEXT("fe"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01")) },
		{ MakeValue(TEXT("01"), TEXT("4BF92F3577B34DA6A3CE929D0E0E4736"), ExampleSpanIdHex, TEXT("01"), TEXT("-extra")), MakeValue(TEXT("01"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), TEXT("-extra")) },
	};
	for (const TTuple<FString, FString>& Pair : UpperAndLower)
	{
		CheckRejected(Pair.Get<0>());
		CAPTURE(Pair.Get<1>());
		CHECK(ParseTraceparent(Pair.Get<1>(), EPeerTrust::Untrusted).IsValid());
	}
}

TEST_CASE("ParseTraceparent - rejects malformed values", "[OnlineTracing][Traceparent]")
{
	SECTION("Wrong lengths.")
	{
		const TCHAR* const Values[] =
		{
			TEXT(""),
			TEXT("00"),
			TEXT("00-"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-0"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e473-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e47366-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b77-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b70-1"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-011"),
			TEXT("0-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("000-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("01-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-011"),
			TEXT("01-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-1"),
		};
		for (const TCHAR* const Value : Values)
		{
			CheckRejected(Value);
		}
	}

	SECTION("Missing, wrong or extra separators.")
	{
		const TCHAR* const Values[] =
		{
			TEXT("004bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e473600f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b701"),
			TEXT("00_4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736_00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7_01"),
			TEXT("00 4bf92f3577b34da6a3ce929d0e0e4736 00f067aa0ba902b7 01"),
			TEXT("00--4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736--00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7--01"),
			TEXT("-00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da-3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067a-0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7--1"),
			TEXT("-0-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
		};
		for (const TCHAR* const Value : Values)
		{
			CheckRejected(Value);
		}
	}

	SECTION("Characters that are not hex digits.")
	{
		const TCHAR* const Values[] =
		{
			TEXT("0g-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e473g-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e47 6-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e47+6-00f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902bz-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-x0f067aa0ba902b7-01"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-0x"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-g1"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-\u0661\u0661"),
			TEXT("00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902\u0661\u0661-01"),
		};
		for (const TCHAR* const Value : Values)
		{
			CheckRejected(Value);
		}
	}

	SECTION("A NUL inside the value.")
	{
		TCHAR Buffer[Version00Length + 1];
		FMemory::Memcpy(Buffer, ExampleSampled, sizeof(Buffer));
		Buffer[10] = TEXT('\0');
		CheckRejected(FStringView(Buffer, Version00Length));
	}

	SECTION("A NUL right after the flags, where a parser that stops at NUL would see a complete value.")
	{
		const FString HigherVersion = MakeValue(TEXT("01"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"));
		TCHAR Buffer[Version00Length + 3];
		FMemory::Memcpy(Buffer, *HigherVersion, Version00Length * sizeof(TCHAR));
		Buffer[Version00Length] = TEXT('\0');
		Buffer[Version00Length + 1] = TEXT('-');
		Buffer[Version00Length + 2] = TEXT('x');
		CheckRejected(FStringView(Buffer, Version00Length + 3));
	}

	SECTION("Surrounding whitespace.")
	{
		CheckRejected(FString(TEXT(" ")) + ExampleSampled);
		CheckRejected(FString(ExampleSampled) + TEXT(" "));
		CheckRejected(FString(TEXT("\t")) + ExampleSampled);
		CheckRejected(FString(ExampleSampled) + TEXT("\r\n"));
	}
}

TEST_CASE("ParseTraceparent - trailing data is rejected under 00 and ignored above it after a dash", "[OnlineTracing][Traceparent]")
{
	SECTION("Version 00 rejects anything after the flags.")
	{
		const TCHAR* const Trailing[] = { TEXT("-"), TEXT("-extra"), TEXT("-00"), TEXT("x"), TEXT("0"), TEXT(",") };
		for (const TCHAR* const Extra : Trailing)
		{
			CheckRejected(MakeValue(TEXT("00"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), Extra));
		}
	}

	SECTION("Above 00, trailing data starting with a dash is accepted and ignored.")
	{
		const TCHAR* const Versions[] = { TEXT("01"), TEXT("cc"), TEXT("fe") };
		const TCHAR* const Trailing[] = { TEXT(""), TEXT("-"), TEXT("-extra"), TEXT("-what-the-future-will-be-like"), TEXT("-UPPER-CASE-AND-!@#"), TEXT("--") };
		for (const TCHAR* const Version : Versions)
		{
			for (const TCHAR* const Extra : Trailing)
			{
				CheckAcceptedAsExample(MakeValue(Version, ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), Extra), true);
				CheckAcceptedAsExample(MakeValue(Version, ExampleTraceIdHex, ExampleSpanIdHex, TEXT("00"), Extra), false);
			}
		}
	}

	SECTION("Above 00, trailing data that does not start with a dash is rejected.")
	{
		const TCHAR* const Trailing[] = { TEXT("x"), TEXT("0"), TEXT("1-extra"), TEXT(" "), TEXT(",-") };
		for (const TCHAR* const Extra : Trailing)
		{
			CheckRejected(MakeValue(TEXT("01"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), Extra));
			CheckRejected(MakeValue(TEXT("fe"), ExampleTraceIdHex, ExampleSpanIdHex, TEXT("01"), Extra));
		}
	}
}

TEST_CASE("ParseTraceparent - keeps only the sampled bit of the flags, whatever the version", "[OnlineTracing][Traceparent]")
{
	struct FFlagsCase
	{
		const TCHAR* Flags;
		bool bExpectSampled;
	};
	const FFlagsCase Cases[] =
	{
		{ TEXT("00"), false },
		{ TEXT("01"), true },
		{ TEXT("02"), false },
		{ TEXT("03"), true },
		{ TEXT("80"), false },
		{ TEXT("81"), true },
		{ TEXT("fe"), false },
		{ TEXT("ff"), true },
	};
	const TCHAR* const Versions[] = { TEXT("00"), TEXT("01"), TEXT("cc"), TEXT("fe") };
	for (const TCHAR* const Version : Versions)
	{
		for (const FFlagsCase& Case : Cases)
		{
			CAPTURE(Version, Case.Flags);
			const FSpanContext Parsed = ParseTraceparent(MakeValue(Version, ExampleTraceIdHex, ExampleSpanIdHex, Case.Flags), EPeerTrust::Trusted);
			REQUIRE(Parsed.IsValid());
			CHECK(Parsed.IsSampled() == Case.bExpectSampled);
			CHECK(Parsed == FSpanContext(TestValues::MakeExampleTraceId(), TestValues::MakeExampleSpanId(), Case.bExpectSampled ? ETraceFlags::Sampled : ETraceFlags::None, ESpanContextOrigin::TrustedRemote));

			// Only the sampled bit survives, so formatting writes 00 or 01.
			const FString Reformatted = FormatToString(Parsed);
			CHECK(Reformatted.Equals(Case.bExpectSampled ? ExampleSampled : ExampleUnsampled, ESearchCase::CaseSensitive));
		}
	}

	// Flags in uppercase or with a non-hex digit are rejected above version 00 too.
	for (const TCHAR* const Version : Versions)
	{
		CheckRejected(MakeValue(Version, ExampleTraceIdHex, ExampleSpanIdHex, TEXT("0B")));
		CheckRejected(MakeValue(Version, ExampleTraceIdHex, ExampleSpanIdHex, TEXT("g1")));
	}
}

TEST_CASE("ParseTraceparent - random and mutated input is rejected or read exactly", "[OnlineTracing][Traceparent]")
{
	// A fixed seed keeps the run deterministic; a failure prints the input that caused it, escaped.
	FRandomStream Random(0x0715ACE);
	// The \0 is deliberate: the parser must reject a NUL anywhere, and AlphabetSize keeps it.
	const TCHAR Alphabet[] = TEXT("0123456789abcdefABCDEF-xg _\t\0");
	const int32 AlphabetSize = UE_ARRAY_COUNT(Alphabet) - 1;
	const TCHAR* const Seeds[] =
	{
		ExampleSampled,
		ExampleUnsampled,
		TEXT("01-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01-extra"),
		TEXT("fe-00000000000000000000000000000001-0000000000000001-03"),
	};
	constexpr int32 NumMutations = 20000;
	constexpr int32 NumRandomValues = 5000;
	// "<trace id>-<span id>", the part of a value between the version and the flags.
	constexpr int32 IdsOffset = 3;
	constexpr int32 IdsLength = Version00Length - 6;

	// A value that parses must carry its ids and sampled bit exactly as written; only a trusted peer's bit is kept.
	int32 NumNulValues = 0;
	const auto CheckParsed = [&NumNulValues](const FStringView Value)
	{
		int32 NulIndex = INDEX_NONE;
		NumNulValues += Value.FindChar(TEXT('\0'), NulIndex) ? 1 : 0;
		for (const EPeerTrust PeerTrust : BothTrusts)
		{
			const FSpanContext Parsed = ParseTraceparent(Value, PeerTrust);
			if (!Parsed.IsValid())
			{
				if (Parsed != FSpanContext())
				{
					CAPTURE(Describe(Value));
					FAIL_CHECK("A rejected value gave a context that is not the invalid one.");
				}
				continue;
			}
			const FString Reformatted = FormatToString(Parsed);
			const bool bLongEnough = Value.Len() >= Version00Length;
			const bool bAskedToSample = bLongEnough && (FParse::HexDigit(Value[Version00Length - 1]) & 1) != 0;
			const bool bReadExactly = bLongEnough
				&& FStringView(Reformatted).Mid(IdsOffset, IdsLength).Equals(Value.Mid(IdsOffset, IdsLength), ESearchCase::CaseSensitive)
				&& Parsed.IsSampled() == (bAskedToSample && PeerTrust == EPeerTrust::Trusted)
				&& Parsed.IsRemote()
				&& Parsed.IsFromUntrustedPeer() == (PeerTrust == EPeerTrust::Untrusted);
			if (!bReadExactly)
			{
				CAPTURE(Describe(Value), Reformatted);
				FAIL_CHECK("An accepted value was not read exactly.");
			}
		}
	};

	// Inputs are built as character arrays: FString::InsertAt and AppendChar skip a NUL.
	int32 NumAccepted = 0;
	for (int32 Index = 0; Index < NumMutations; ++Index)
	{
		const TCHAR* const Seed = Seeds[Random.RandHelper(UE_ARRAY_COUNT(Seeds))];
		TArray<TCHAR> Chars(Seed, FCString::Strlen(Seed));
		const int32 NumEdits = 1 + Random.RandHelper(3);
		for (int32 Edit = 0; Edit < NumEdits; ++Edit)
		{
			const int32 Position = Chars.IsEmpty() ? 0 : Random.RandHelper(Chars.Num());
			const TCHAR Char = Alphabet[Random.RandHelper(AlphabetSize)];
			switch (Random.RandHelper(4))
			{
			case 0:
				if (!Chars.IsEmpty())
				{
					Chars[Position] = Char;
				}
				break;
			case 1:
				Chars.Insert(Char, Position);
				break;
			case 2:
				if (!Chars.IsEmpty())
				{
					Chars.RemoveAt(Position);
				}
				break;
			default:
				Chars.SetNum(Position);
				break;
			}
		}
		const FStringView Value(Chars.GetData(), Chars.Num());
		CheckParsed(Value);
		NumAccepted += ParseTraceparent(Value, EPeerTrust::Trusted).IsValid() ? 1 : 0;
	}

	for (int32 Index = 0; Index < NumRandomValues; ++Index)
	{
		TArray<TCHAR> Chars;
		const int32 Length = Random.RandHelper(Version00Length + 16);
		for (int32 CharIndex = 0; CharIndex < Length; ++CharIndex)
		{
			Chars.Add(Alphabet[Random.RandHelper(AlphabetSize)]);
		}
		CheckParsed(FStringView(Chars.GetData(), Chars.Num()));
	}

	// The NULs in the alphabet really reach the parser.
	CHECK(NumNulValues > NumRandomValues / 4);

	// Some mutations leave a valid value (a changed hex digit), so the accepting path was exercised too.
	CHECK(NumAccepted > 0);
	CHECK(NumAccepted < NumMutations);
}

TEST_CASE("ParseTraceparent - reads only the characters in the view", "[OnlineTracing][Traceparent]")
{
	const FString Longer = FString(ExampleSampled) + TEXT("zzzz");
	const FStringView Prefix = FStringView(Longer).Left(Version00Length);
	CheckAcceptedAsExample(Prefix, true);

	const FString Embedded = FString(TEXT("traceparent=")) + ExampleUnsampled + TEXT(";next");
	const FStringView Middle = FStringView(Embedded).Mid(12, Version00Length);
	CheckAcceptedAsExample(Middle, false);
}

} // UE::Online::Trace
