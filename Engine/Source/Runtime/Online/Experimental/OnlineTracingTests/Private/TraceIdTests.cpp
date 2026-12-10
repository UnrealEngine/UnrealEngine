// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/UnrealMemory.h"
#include "Online/Trace/TraceIds.h"
#include "TestHarness.h"
#include "TraceTestValues.h"

namespace UE::Online::Trace
{

TEST_CASE("FTraceId - IsValid - all zero is invalid, any non-zero byte is valid", "[OnlineTracing][TraceId]")
{
	CHECK_FALSE(FTraceId().IsValid());

	const uint8 ZeroBytes[FTraceId::NumBytes] = {};
	CHECK_FALSE(FTraceId(ZeroBytes).IsValid());

	uint8 FirstByteSet[FTraceId::NumBytes] = {};
	FirstByteSet[0] = 0x01;
	CHECK(FTraceId(FirstByteSet).IsValid());

	uint8 LastByteSet[FTraceId::NumBytes] = {};
	LastByteSet[FTraceId::NumBytes - 1] = 0x80;
	CHECK(FTraceId(LastByteSet).IsValid());
}

TEST_CASE("FSpanId - IsValid - all zero is invalid, any non-zero byte is valid", "[OnlineTracing][TraceId]")
{
	CHECK_FALSE(FSpanId().IsValid());

	const uint8 ZeroBytes[FSpanId::NumBytes] = {};
	CHECK_FALSE(FSpanId(ZeroBytes).IsValid());

	uint8 FirstByteSet[FSpanId::NumBytes] = {};
	FirstByteSet[0] = 0x01;
	CHECK(FSpanId(FirstByteSet).IsValid());

	uint8 LastByteSet[FSpanId::NumBytes] = {};
	LastByteSet[FSpanId::NumBytes - 1] = 0x80;
	CHECK(FSpanId(LastByteSet).IsValid());
}

TEST_CASE("FTraceId and FSpanId - GetBytes - return the bytes they were built from", "[OnlineTracing][TraceId]")
{
	const FTraceId TraceId = TestValues::MakeExampleTraceId();
	const TConstArrayView<uint8> Bytes = TraceId.GetBytes();

	REQUIRE(Bytes.Num() == FTraceId::NumBytes);
	for (int32 Index = 0; Index < FTraceId::NumBytes; ++Index)
	{
		CAPTURE(Index);
		CHECK(Bytes[Index] == TestValues::ExampleTraceIdBytes[Index]);
	}

	const FSpanId SpanId = TestValues::MakeExampleSpanId();
	const TConstArrayView<uint8> SpanBytes = SpanId.GetBytes();

	REQUIRE(SpanBytes.Num() == FSpanId::NumBytes);
	for (int32 Index = 0; Index < FSpanId::NumBytes; ++Index)
	{
		CAPTURE(Index);
		CHECK(SpanBytes[Index] == TestValues::ExampleSpanIdBytes[Index]);
	}
}

TEST_CASE("FTraceId - equality - compares every byte", "[OnlineTracing][TraceId]")
{
	const FTraceId Example = TestValues::MakeExampleTraceId();
	CHECK(Example == TestValues::MakeExampleTraceId());
	CHECK_FALSE(Example != TestValues::MakeExampleTraceId());
	CHECK(FTraceId() == FTraceId());

	for (int32 Index = 0; Index < FTraceId::NumBytes; ++Index)
	{
		CAPTURE(Index);
		uint8 OneByteDiffers[FTraceId::NumBytes];
		FMemory::Memcpy(OneByteDiffers, TestValues::ExampleTraceIdBytes, FTraceId::NumBytes);
		OneByteDiffers[Index] ^= 0x01;
		CHECK(Example != FTraceId(OneByteDiffers));
		CHECK_FALSE(Example == FTraceId(OneByteDiffers));
	}
	CHECK(Example != FTraceId());
}

TEST_CASE("FSpanId - equality - compares every byte", "[OnlineTracing][TraceId]")
{
	const FSpanId Example = TestValues::MakeExampleSpanId();
	CHECK(Example == TestValues::MakeExampleSpanId());
	CHECK_FALSE(Example != TestValues::MakeExampleSpanId());
	CHECK(FSpanId() == FSpanId());

	for (int32 Index = 0; Index < FSpanId::NumBytes; ++Index)
	{
		CAPTURE(Index);
		uint8 OneByteDiffers[FSpanId::NumBytes];
		FMemory::Memcpy(OneByteDiffers, TestValues::ExampleSpanIdBytes, FSpanId::NumBytes);
		OneByteDiffers[Index] ^= 0x01;
		CHECK(Example != FSpanId(OneByteDiffers));
		CHECK_FALSE(Example == FSpanId(OneByteDiffers));
	}
	CHECK(Example != FSpanId());
}

TEST_CASE("FTraceId - copies are equal and independent", "[OnlineTracing][TraceId]")
{
	const FTraceId Original = TestValues::MakeExampleTraceId();
	FTraceId Copy = Original;
	CHECK(Copy == Original);

	Copy = FTraceId();
	CHECK_FALSE(Copy.IsValid());
	CHECK(Original == TestValues::MakeExampleTraceId());
}

TEST_CASE("FTraceId - LexToString - 32 lowercase hex characters", "[OnlineTracing][TraceId]")
{
	const FString Text = LexToString(TestValues::MakeExampleTraceId());
	CAPTURE(Text);
	CHECK(Text.Len() == 32);
	CHECK(Text.Equals(TEXT("4bf92f3577b34da6a3ce929d0e0e4736"), ESearchCase::CaseSensitive));

	const FString ZeroText = LexToString(FTraceId());
	CAPTURE(ZeroText);
	CHECK(ZeroText.Equals(TEXT("00000000000000000000000000000000"), ESearchCase::CaseSensitive));

	uint8 AllHighBytes[FTraceId::NumBytes];
	FMemory::Memset(AllHighBytes, 0xAB, FTraceId::NumBytes);
	const FString HighText = LexToString(FTraceId(AllHighBytes));
	CAPTURE(HighText);
	CHECK(HighText.Equals(TEXT("abababababababababababababababab"), ESearchCase::CaseSensitive));
}

TEST_CASE("FSpanId - LexToString - 16 lowercase hex characters", "[OnlineTracing][TraceId]")
{
	const FString Text = LexToString(TestValues::MakeExampleSpanId());
	CAPTURE(Text);
	CHECK(Text.Len() == 16);
	CHECK(Text.Equals(TEXT("00f067aa0ba902b7"), ESearchCase::CaseSensitive));

	const FString ZeroText = LexToString(FSpanId());
	CAPTURE(ZeroText);
	CHECK(ZeroText.Equals(TEXT("0000000000000000"), ESearchCase::CaseSensitive));

	uint8 AllHighBytes[FSpanId::NumBytes];
	FMemory::Memset(AllHighBytes, 0xFE, FSpanId::NumBytes);
	const FString HighText = LexToString(FSpanId(AllHighBytes));
	CAPTURE(HighText);
	CHECK(HighText.Equals(TEXT("fefefefefefefefe"), ESearchCase::CaseSensitive));
}

} // UE::Online::Trace
