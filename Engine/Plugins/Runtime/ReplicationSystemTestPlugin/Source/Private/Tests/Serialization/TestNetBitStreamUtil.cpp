// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Logging/LogScopedVerbosityOverride.h"

namespace UE::Net::Private
{

class FNetBitStreamUtilTest : public FNetworkAutomationTestSuiteFixture
{
protected:
	enum : unsigned
	{
		BitStreamBufferSize = 1024,
	};

	FNetBitStreamReader Reader;
	FNetBitStreamWriter Writer;
	uint32 BitStreamBuffer[BitStreamBufferSize];
};

//const char* EmptyString = "";
//const char* ANSIString = "Just a regular ANSI string";
//const char* UTF8EncodedString = ;

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestEmptyString)
{
	const FString EmptyString("");

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, EmptyString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());
	UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

	FString String;
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadString(&Reader, String);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(String, EmptyString);
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestANSIString)
{
	const FString ANSIString(TEXT("An ANSI string"));

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, ANSIString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());
	UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

	FString String;
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadString(&Reader, String);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(String, ANSIString);
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestWideString)
{
	const FString WideString(UTF8_TO_TCHAR("\xf0\x9f\x98\x86\xf0\x9f\x80\x9c\xe2\x82\xac\xc2\xa9"));

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, WideString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());
	UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

	FString String;
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadString(&Reader, String);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(String, WideString);
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestAsciiCharsUseSevenBitsEach)
{
	const TCHAR Chars[] = TEXT("Hello, ASCII!");
	constexpr uint32 CharCount = UE_ARRAY_COUNT(Chars) - 1U;

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteAsciiChars(&Writer, Chars, CharCount);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());
	UE_NET_ASSERT_EQ(Writer.GetPosBits(), 7U * CharCount);

	TCHAR ReadChars[CharCount] = {};
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadAsciiChars(&Reader, ReadChars, CharCount);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(FString::ConstructFromPtrSize(ReadChars, CharCount), FString::ConstructFromPtrSize(Chars, CharCount));
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestWriteAsciiCharsDropsHighBit)
{
	// Out of range on purpose: the high bits must not leak into the characters that follow.
	constexpr uint32 CharCount = 40;
	uint8 Chars[CharCount];
	for (uint32 CharIt = 0; CharIt != CharCount; ++CharIt)
	{
		Chars[CharIt] = static_cast<uint8>(('A' + CharIt % 26) | 0x80);
	}

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteAsciiChars(&Writer, Chars, CharCount);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());
	UE_NET_ASSERT_EQ(Writer.GetPosBits(), 7U * CharCount);

	uint8 ReadChars[CharCount] = {};
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadAsciiChars(&Reader, ReadChars, CharCount);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	for (uint32 CharIt = 0; CharIt != CharCount; ++CharIt)
	{
		UE_NET_ASSERT_EQ(static_cast<uint32>(ReadChars[CharIt]), static_cast<uint32>('A' + CharIt % 26));
	}
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestReadAsciiCharsOverflowsOnTruncatedStream)
{
	const TCHAR Chars[] = TEXT("abcd");
	constexpr uint32 CharCount = UE_ARRAY_COUNT(Chars) - 1U;

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteAsciiChars(&Writer, Chars, CharCount);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());

	TCHAR ReadChars[CharCount];
	for (TCHAR& ReadChar : ReadChars)
	{
		ReadChar = TCHAR('?');
	}

	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits() - 1U);
	ReadAsciiChars(&Reader, ReadChars, CharCount);
	UE_NET_ASSERT_TRUE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(FString::ConstructFromPtrSize(ReadChars, CharCount - 1U), FString::ConstructFromPtrSize(Chars, CharCount - 1U));
	UE_NET_ASSERT_EQ(static_cast<uint32>(ReadChars[CharCount - 1U]), 0U);
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestASCIIStringUsesSevenBitsPerCharacter)
{
	const FString ASCIIString(TEXT("An ASCII string"));

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, ASCIIString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());

	// Reading the header rather than recomputing its size keeps this independent of how the length is packed.
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	UE_NET_ASSERT_FALSE(Reader.ReadBool());
	UE_NET_ASSERT_EQ(static_cast<uint32>(ReadPackedUint16(&Reader)), static_cast<uint32>(ASCIIString.Len()));
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());

	const uint32 PayloadBitCount = Writer.GetPosBits() - Reader.GetPosBits();
	UE_NET_ASSERT_EQ(PayloadBitCount, 7U * static_cast<uint32>(ASCIIString.Len()));
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestAllASCIICharactersRoundTrip)
{
	// NUL is excluded; it would terminate the FString early.
	FString ASCIIString;
	for (TCHAR Char = 1; Char < 128; ++Char)
	{
		ASCIIString.AppendChar(Char);
	}

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, ASCIIString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());

	FString String;
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadString(&Reader, String);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(String, ASCIIString);
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestNonASCIIStringIsWrittenAsWholeBytes)
{
	const FString WideString(UTF8_TO_TCHAR("\xf0\x9f\x98\x86\xf0\x9f\x80\x9c\xe2\x82\xac\xc2\xa9"));

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, WideString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());

	// The encoded payload is a byte stream. Packing it 7 bits at a time would corrupt it.
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	UE_NET_ASSERT_TRUE(Reader.ReadBool());
	const uint32 EncodedByteCount = ReadPackedUint16(&Reader);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_GT(EncodedByteCount, 0U);

	const uint32 PayloadBitCount = Writer.GetPosBits() - Reader.GetPosBits();
	UE_NET_ASSERT_EQ(PayloadBitCount, 8U * EncodedByteCount);
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestTruncatedASCIIStringClearsOutString)
{
	const FString ASCIIString(TEXT("An ASCII string"));

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	WriteString(&Writer, ASCIIString);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());

	// The out parameter is cleared even when the read fails.
	FString String(TEXT("Contents from a previous read"));
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits() - 1U);
	{
		// Suppress Iris internal error, since we're intentionally causing one.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogSerialization, ELogVerbosity::Fatal);
		ReadString(&Reader, String);
	}

	UE_NET_ASSERT_TRUE(Reader.IsOverflown());
	UE_NET_ASSERT_TRUE(String.IsEmpty());
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestUnencodableStringWritesPackedLength)
{
	// Short enough to pass the character count check, but the encoded form overflows the 16 bit length.
	constexpr int32 CharCount = 30000;
	FString TooLongWhenEncodedString;
	TooLongWhenEncodedString.Reserve(CharCount);
	for (int32 CharIt = 0; CharIt != CharCount; ++CharIt)
	{
		TooLongWhenEncodedString.AppendChar(TCHAR(0x20AC));
	}

	constexpr uint32 SentinelBitCount = 6U;
	constexpr uint32 Sentinel = 0x2AU;

	Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

	{
		// Suppress Iris internal error, since we're intentionally causing one.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogSerialization, ELogVerbosity::Fatal);
		WriteString(&Writer, TooLongWhenEncodedString);
	}

	Writer.WriteBits(Sentinel, SentinelBitCount);
	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());

	// One flag bit plus a packed zero length, which ReadPackedUint16 reads as nine bits.
	UE_NET_ASSERT_EQ(Writer.GetPosBits(), 1U + 9U + SentinelBitCount);

	FString String;
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	ReadString(&Reader, String);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_TRUE(String.IsEmpty());
	UE_NET_ASSERT_EQ(Reader.ReadBits(SentinelBitCount), Sentinel);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestTooLongStringWritesEmptyString)
{
	constexpr int32 VeryLongStringLength = 77777;

	FString VeryLongString;
	VeryLongString.Appendf(TEXT("%*c"), VeryLongStringLength, 'y');
	UE_NET_ASSERT_EQ(VeryLongString.Len(), VeryLongStringLength);

	TArray<uint8> VeryLargeBuffer;
	VeryLargeBuffer.SetNumUninitialized(Align(VeryLongStringLength + 1024, 4));
	Writer.InitBytes(VeryLargeBuffer.GetData(), VeryLargeBuffer.Num());
	
	// Suppress Iris internal error, since we're intentionally causing one.
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogSerialization, ELogVerbosity::Fatal);
		WriteString(&Writer, VeryLongString);
	}

	Writer.CommitWrites();
	UE_NET_ASSERT_FALSE(Writer.IsOverflown());
	UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

	FString String;
	Reader.InitBits(VeryLargeBuffer.GetData(), Writer.GetPosBits());
	ReadString(&Reader, String);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_EQ(String, FString());

	// Reset Writer to avoid write after free.
	Writer = FNetBitStreamWriter();
}

UE_NET_TEST_FIXTURE(FNetBitStreamUtilTest, TestReadWriteBytes)
{
	alignas(16) const char SrcBuffer[] = "012345679";

	// Test write from offset
	{
		Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

		const char* SrcBytes = SrcBuffer + 1;
		const uint32 ByteCount = 3U;

		WriteBytes(&Writer, reinterpret_cast<const uint8*>(SrcBytes), ByteCount);
		Writer.CommitWrites();

		UE_NET_ASSERT_FALSE(Writer.IsOverflown());
		UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

		char DstBytes[ByteCount];

		Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
		ReadBytes(&Reader, reinterpret_cast<uint8*>(DstBytes), ByteCount);
		UE_NET_ASSERT_FALSE(Reader.IsOverflown());
		UE_NET_ASSERT_EQ(FCStringAnsi::Strncmp(SrcBytes, DstBytes, ByteCount), 0);
	}

	// Test write entire buffer
	{
		Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

		const char* SrcBytes = SrcBuffer;
		const uint32 ByteCount = 10;

		WriteBytes(&Writer, reinterpret_cast<const uint8*>(SrcBytes), ByteCount);
		Writer.CommitWrites();

		UE_NET_ASSERT_FALSE(Writer.IsOverflown());
		UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

		char DstBytes[ByteCount];

		Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
		ReadBytes(&Reader, reinterpret_cast<uint8*>(DstBytes), ByteCount);
		UE_NET_ASSERT_FALSE(Reader.IsOverflown());
		UE_NET_ASSERT_EQ(FCStringAnsi::Strncmp(SrcBytes, DstBytes, ByteCount), 0);
	}

	// Test write with misaligned start
	{
		Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

		const char* SrcBytes = SrcBuffer + 3;
		const uint32 ByteCount = 6;

		WriteBytes(&Writer, reinterpret_cast<const uint8*>(SrcBytes), ByteCount);
		Writer.CommitWrites();

		UE_NET_ASSERT_FALSE(Writer.IsOverflown());
		UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

		char DstBytes[ByteCount];

		Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
		ReadBytes(&Reader, reinterpret_cast<uint8*>(DstBytes), ByteCount);
		UE_NET_ASSERT_FALSE(Reader.IsOverflown());
		UE_NET_ASSERT_EQ(FCStringAnsi::Strncmp(SrcBytes, DstBytes, ByteCount), 0);
	}

	// Test read to offset
	{
		Writer.InitBytes(BitStreamBuffer, BitStreamBufferSize);

		const char* SrcBytes = SrcBuffer;
		const uint32 ByteCount = 10;
		const uint32 DstOffset = 3;

		WriteBytes(&Writer, reinterpret_cast<const uint8*>(SrcBytes), ByteCount);
		Writer.CommitWrites();

		UE_NET_ASSERT_FALSE(Writer.IsOverflown());
		UE_NET_ASSERT_GT(Writer.GetPosBits(), 0U);

		alignas(16) char DstBuffer[16] = {};

		char* DstBytes = DstBuffer + DstOffset;

		Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
		ReadBytes(&Reader, reinterpret_cast<uint8*>(DstBytes), ByteCount);

		UE_NET_ASSERT_FALSE(Reader.IsOverflown());
		UE_NET_ASSERT_EQ(FCStringAnsi::Strncmp(SrcBytes, DstBytes, ByteCount), 0);
		// Verify byte before and after
		UE_NET_ASSERT_EQ(DstBuffer[DstOffset - 1], (char)0);
		UE_NET_ASSERT_EQ(DstBuffer[DstOffset + ByteCount], (char)0);
	}
}


}
