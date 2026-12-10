// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// gRPC header / trailer mapping: grpc-timeout formatting, request-header construction from
// FGrpcCallOptions, response-trailer parsing into FGrpcError, the grpc-message percent codec,
// and the FGrpcMetadata multimap semantics those rely on.

#include "CoreMinimal.h"
#include "TestHarness.h"
#include "Misc/Timespan.h"

#include "GrpcCore/GrpcCallOptions.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcStatus.h"

#include "GrpcTestUtils.h"

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;

TEST_CASE("GrpcCore::Headers::Metadata lowercases keys and supports duplicates", "[GrpcCore][Headers][MustPass]")
{
	FGrpcMetadata Md;
	Md.Add(TEXT("X-Custom"), TEXT("one"));
	Md.Add(TEXT("x-custom"), TEXT("two")); // duplicate key (case-insensitive)

	// Keys are lowercased on insert.
	const FString* First = Md.Find(TEXT("x-custom"));
	REQUIRE(First != nullptr);
	CHECK(*First == TEXT("one")); // Find returns the FIRST entry's value

	TArray<FString> All;
	Md.GetAll(TEXT("x-custom"), All);
	REQUIRE(All.Num() == 2);
	CHECK(All[0] == TEXT("one"));
	CHECK(All[1] == TEXT("two"));

	// Set replaces all duplicates with a single value.
	Md.Set(TEXT("X-Custom"), TEXT("only"));
	All.Reset();
	Md.GetAll(TEXT("x-custom"), All);
	REQUIRE(All.Num() == 1);
	CHECK(All[0] == TEXT("only"));

	CHECK_FALSE(Md.IsEmpty());
	Md.Reset();
	CHECK(Md.IsEmpty());
	CHECK(Md.Find(TEXT("x-custom")) == nullptr);
}

TEST_CASE("GrpcCore::Headers::FormatGrpcTimeout picks coarsest exact unit", "[GrpcCore][Headers][MustPass]")
{
	using UE::Grpc::Header_GrpcTimeout;

	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromHours(2))        == TEXT("2H"));
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromMinutes(5))      == TEXT("5M"));
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromSeconds(30))     == TEXT("30S"));
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromMilliseconds(1)) == TEXT("1m"));

	// 90 seconds is not a whole minute -> falls to seconds.
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromSeconds(90)) == TEXT("90S"));

	// 1500 ms = 1.5 s -> not whole seconds -> milliseconds.
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromMilliseconds(1500)) == TEXT("1500m"));

	// Microsecond-resolution value.
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromMicroseconds(250)) == TEXT("250u"));

	// Zero / negative clamp to an immediate deadline.
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::Zero())          == TEXT("0n"));
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromSeconds(-1)) == TEXT("0n"));

	// Not exact in any unit within 8 digits: the FINEST unit that fits, rounded up (never "1H").
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::FromSeconds(1.0 / 3.0)) == TEXT("333334u"));
	// 100.0000001 s: microseconds overflow 8 digits, milliseconds fit (rounded up).
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan(ETimespan::TicksPerSecond * 100 + 1)) == TEXT("100001m"));

	// Huge deadlines: no int64 overflow (Ticks * 100 would wrap negative here), rounded up in hours.
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan(100000000000000001LL)) == TEXT("2777778H"));
	// At or past the largest encodable value: clamped to 99999999H.
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan(ETimespan::TicksPerHour * 99999999LL - 1)) == TEXT("99999999H"));
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan::MaxValue()) == TEXT("99999999H"));
	CHECK(FGrpcCallOptions::FormatGrpcTimeout(FTimespan(MAX_int64 - 1)) == TEXT("99999999H"));
}

TEST_CASE("GrpcCore::Headers::BuildRequestHeaders emits standard + option headers", "[GrpcCore][Headers][MustPass]")
{
	using namespace UE::Grpc;

	FGrpcCallOptions Options;
	Options.Deadline = FTimespan::FromSeconds(5);
	Options.AuthToken = TEXT("abc123");
	Options.Metadata.Add(TEXT("x-trace-id"), TEXT("deadbeef"));

	FGrpcMetadata Headers;
	BuildRequestHeaders(TEXT("example.com"), TEXT("/grpc.test.v1.EchoService/Echo"), Options, Headers);

	const FString* ContentType = Headers.Find(Header_ContentType);
	REQUIRE(ContentType != nullptr);
	CHECK(*ContentType == ContentType_Grpc);

	const FString* TE = Headers.Find(Header_TE);
	REQUIRE(TE != nullptr);
	CHECK(*TE == TEXT("trailers"));

	const FString* Timeout = Headers.Find(Header_GrpcTimeout);
	REQUIRE(Timeout != nullptr);
	CHECK(*Timeout == TEXT("5S"));

	const FString* Auth = Headers.Find(Header_Authorization);
	REQUIRE(Auth != nullptr);
	CHECK(*Auth == TEXT("Bearer abc123"));

	const FString* Trace = Headers.Find(TEXT("x-trace-id"));
	REQUIRE(Trace != nullptr);
	CHECK(*Trace == TEXT("deadbeef"));

	// Pseudo-headers are the transport's responsibility; they must NOT be emitted here.
	CHECK(Headers.Find(Header_Method) == nullptr);
	CHECK(Headers.Find(Header_Path) == nullptr);
	CHECK(Headers.Find(Header_Scheme) == nullptr);
	CHECK(Headers.Find(Header_Authority) == nullptr);
}

TEST_CASE("GrpcCore::Headers::BuildRequestHeaders omits unset options", "[GrpcCore][Headers][MustPass]")
{
	using namespace UE::Grpc;

	FGrpcCallOptions Options; // no deadline, no token, no metadata
	FGrpcMetadata Headers;
	BuildRequestHeaders(TEXT("example.com"), TEXT("/x/y"), Options, Headers);

	CHECK(Headers.Find(Header_ContentType) != nullptr);
	CHECK(Headers.Find(Header_TE) != nullptr);
	CHECK(Headers.Find(Header_GrpcTimeout) == nullptr);
	CHECK(Headers.Find(Header_Authorization) == nullptr);
}

TEST_CASE("GrpcCore::Headers::BuildRequestHeaders drops reserved custom metadata keys", "[GrpcCore][Headers][MustPass]")
{
	using namespace UE::Grpc;

	auto AddReserved = [](FGrpcCallOptions& Options)
	{
		Options.Metadata.Add(TEXT(":authority"), TEXT("evil.example"));
		Options.Metadata.Add(TEXT(":path"), TEXT("/other"));
		Options.Metadata.Add(TEXT("Content-Type"), TEXT("text/plain"));
		Options.Metadata.Add(TEXT("te"), TEXT("gzip"));
		Options.Metadata.Add(TEXT("grpc-timeout"), TEXT("1n"));
		Options.Metadata.Add(TEXT("grpc-status"), TEXT("0"));
		Options.Metadata.Add(TEXT("grpc-message"), TEXT("hi"));
		Options.Metadata.Add(TEXT("grpc-encoding"), TEXT("gzip"));
		Options.Metadata.Add(TEXT("grpc-accept-encoding"), TEXT("gzip"));
		Options.Metadata.Add(TEXT("authorization"), TEXT("Basic other"));
		Options.Metadata.Add(TEXT("x-trace-id"), TEXT("deadbeef"));
		Options.Metadata.Add(TEXT("X-Custom"), TEXT("two"));
		Options.Metadata.Add(TEXT("x-custom"), TEXT("three"));
		Options.Metadata.Add(TEXT("user-agent"), TEXT("my-agent"));
	};
	auto Count = [](const FGrpcMetadata& Headers, const TCHAR* Key)
	{
		TArray<FString> Values;
		Headers.GetAll(Key, Values);
		return Values.Num();
	};

	// With an auth token: the token owns authorization.
	{
		FGrpcCallOptions Options;
		Options.AuthToken = TEXT("tok");
		Options.Deadline = FTimespan::FromSeconds(5);
		AddReserved(Options);
		FGrpcMetadata Headers;
		{
			GrpcTest::FScopedLogSuppression QuietReserved(LogGrpcCore); // the drop is logged at Warning on purpose
			BuildRequestHeaders(TEXT("example.com"), TEXT("/x/y"), Options, Headers);
		}

		CHECK(Count(Headers, Header_Authority) == 0);
		CHECK(Count(Headers, Header_Path) == 0);
		REQUIRE(Count(Headers, Header_ContentType) == 1);
		CHECK(*Headers.Find(Header_ContentType) == ContentType_Grpc);
		REQUIRE(Count(Headers, Header_TE) == 1);
		CHECK(*Headers.Find(Header_TE) == TEXT("trailers"));
		REQUIRE(Count(Headers, Header_GrpcTimeout) == 1);
		CHECK(*Headers.Find(Header_GrpcTimeout) == TEXT("5S"));
		CHECK(Count(Headers, Header_GrpcStatus) == 0);
		CHECK(Count(Headers, Header_GrpcMessage) == 0);
		CHECK(Count(Headers, TEXT("grpc-encoding")) == 0);
		CHECK(Count(Headers, TEXT("grpc-accept-encoding")) == 0);
		REQUIRE(Count(Headers, Header_Authorization) == 1);
		CHECK(*Headers.Find(Header_Authorization) == TEXT("Bearer tok"));

		// Normal keys pass, duplicates kept.
		CHECK(Count(Headers, TEXT("x-trace-id")) == 1);
		CHECK(Count(Headers, TEXT("x-custom")) == 2);
		CHECK(Count(Headers, TEXT("user-agent")) == 1);
	}

	// Without an auth token: a caller-supplied authorization passes through.
	{
		FGrpcCallOptions Options;
		AddReserved(Options);
		FGrpcMetadata Headers;
		{
			GrpcTest::FScopedLogSuppression QuietReserved(LogGrpcCore);
			BuildRequestHeaders(TEXT("example.com"), TEXT("/x/y"), Options, Headers);
		}
		REQUIRE(Count(Headers, Header_Authorization) == 1);
		CHECK(*Headers.Find(Header_Authorization) == TEXT("Basic other"));
		CHECK(Count(Headers, Header_GrpcTimeout) == 0);
		CHECK(Count(Headers, Header_Authority) == 0);
	}
}

TEST_CASE("GrpcCore::Headers::ParseTrailers maps status and decodes message", "[GrpcCore][Headers][MustPass]")
{
	using namespace UE::Grpc;

	// OK status, no message.
	{
		FGrpcMetadata Trailers;
		Trailers.Set(Header_GrpcStatus, TEXT("0"));
		const FGrpcError Error = ParseTrailers(Trailers);
		CHECK(Error.Status == EGrpcStatus::Ok);
		CHECK(Error.Message.IsEmpty());
	}

	// Non-OK status with a percent-encoded message.
	{
		FGrpcMetadata Trailers;
		Trailers.Set(Header_GrpcStatus, TEXT("5"));
		Trailers.Set(Header_GrpcMessage, TEXT("not%20found"));
		const FGrpcError Error = ParseTrailers(Trailers);
		CHECK(Error.Status == EGrpcStatus::NotFound);
		CHECK(Error.Message == TEXT("not found"));
	}

	// Missing grpc-status -> Unknown.
	{
		FGrpcMetadata Trailers;
		const FGrpcError Error = ParseTrailers(Trailers);
		CHECK(Error.Status == EGrpcStatus::Unknown);
	}

	// Non-numeric status -> Unknown.
	{
		FGrpcMetadata Trailers;
		Trailers.Set(Header_GrpcStatus, TEXT("oops"));
		const FGrpcError Error = ParseTrailers(Trailers);
		CHECK(Error.Status == EGrpcStatus::Unknown);
	}
}

TEST_CASE("GrpcCore::Headers::PercentCodec round-trips grpc-message", "[GrpcCore][Headers][MustPass]")
{
	using namespace UE::Grpc;

	// Printable ASCII passes through unchanged.
	CHECK(PercentEncodeGrpcMessage(TEXT("hello world")) == TEXT("hello world"));

	// '%' itself and control bytes are escaped.
	CHECK(PercentEncodeGrpcMessage(TEXT("100%")) == TEXT("100%25"));

	// Round-trip a string with spaces, percent, and non-ASCII (UTF-8) content.
	const FString Original = TEXT("error: 50% off \xC3\xA9\xC3\xA8 \tnow");
	const FString Encoded = PercentEncodeGrpcMessage(Original);
	// The encoded form must be pure printable ASCII (safe on the wire).
	for (int32 i = 0; i < Encoded.Len(); ++i)
	{
		const TCHAR Ch = Encoded[i];
		CHECK((Ch >= 0x20 && Ch <= 0x7E));
	}
	CHECK(PercentDecodeGrpcMessage(Encoded) == Original);
}

TEST_CASE("GrpcCore::Headers::ParseTrailers maps out-of-range or overflowing grpc-status to Unknown", "[GrpcCore][Headers][MustPass]")
{
	using namespace UE::Grpc;

	auto StatusOf = [](const TCHAR* Value)
	{
		FGrpcMetadata Trailers;
		Trailers.Set(Header_GrpcStatus, Value);
		return ParseTrailers(Trailers).Status;
	};

	CHECK(StatusOf(TEXT("0")) == EGrpcStatus::Ok);
	CHECK(StatusOf(TEXT("14")) == EGrpcStatus::Unavailable);
	CHECK(StatusOf(TEXT("16")) == EGrpcStatus::Unauthenticated);
	CHECK(StatusOf(TEXT("17")) == EGrpcStatus::Unknown);
	// 2^32 truncates to 0 through a 64-bit long (LP64 wcstol); it must not read as OK on any platform.
	CHECK(StatusOf(TEXT("4294967296")) == EGrpcStatus::Unknown);
	CHECK(StatusOf(TEXT("4294967310")) == EGrpcStatus::Unknown);
	CHECK(StatusOf(TEXT("99999999999999999999999")) == EGrpcStatus::Unknown);
	CHECK(StatusOf(TEXT("")) == EGrpcStatus::Unknown);
}
