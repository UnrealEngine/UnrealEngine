// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Utils/BitstreamReader.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AVCodecCore::Tests
{
	namespace
	{
		constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBitstreamReaderNumBitsRemaining, "System.Plugins.AVCodecs.BitstreamReader.NumBitsRemaining", TestFlags)
	bool FBitstreamReaderNumBitsRemaining::RunTest(const FString& Parameters)
	{
		uint8			 Data[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
		FBitstreamReader Reader(Data, sizeof(Data));

		TestEqual(TEXT("Untouched buffer reports every bit"), static_cast<int32>(Reader.NumBitsRemaining()), 32);

		// The count used to add the current byte's unread bits to a byte count that already included that byte,
		// so an unaligned cursor over-reported by 8.
		Reader.ReadBits(3);
		TestEqual(TEXT("Three bits in"), static_cast<int32>(Reader.NumBitsRemaining()), 29);

		Reader.ReadBits(5);
		TestEqual(TEXT("Back on a byte boundary"), static_cast<int32>(Reader.NumBitsRemaining()), 24);

		Reader.ReadBits(23);
		TestEqual(TEXT("One bit left"), static_cast<int32>(Reader.NumBitsRemaining()), 1);

		Reader.ReadBits(1);
		TestEqual(TEXT("Exhausted"), static_cast<int32>(Reader.NumBitsRemaining()), 0);
		TestFalse(TEXT("Reading exactly to the end is not an overrun"), Reader.HasOverrun());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBitstreamReaderCursorPastEnd, "System.Plugins.AVCodecs.BitstreamReader.CursorPastEnd", TestFlags)
	bool FBitstreamReaderCursorPastEnd::RunTest(const FString& Parameters)
	{
		uint8			 Data[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
		FBitstreamReader Reader(Data, sizeof(Data));

		// SkipBytes does not stop at the end of the buffer. NumBytesRemaining used to subtract an unsigned
		// cursor that had passed DataSize, and the wrap made PeekBits size its loads from a huge value.
		Reader.SkipBytes(16);

		TestEqual(TEXT("Byte count clamps rather than wrapping"), static_cast<int32>(Reader.NumBytesRemaining()), 0);
		TestEqual(TEXT("Bit count clamps rather than wrapping"), static_cast<int32>(Reader.NumBitsRemaining()), 0);
		TestTrue(TEXT("Passing the end is flagged"), Reader.HasOverrun());

		// With the clamp in place this takes the zero fill path instead of loading four bytes from out of bounds.
		TestEqual(TEXT("Peeking past the end reads zero"), static_cast<int32>(Reader.PeekBits(32)), 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBitstreamReaderExpGolomb, "System.Plugins.AVCodecs.BitstreamReader.ExpGolomb", TestFlags)
	bool FBitstreamReaderExpGolomb::RunTest(const FString& Parameters)
	{
		// ue(v) codes for 0, 1, 2, 3 laid end to end: 1 010 011 00100, zero padded to two bytes.
		uint8			 Data[2] = { 0xA6, 0x40 };
		FBitstreamReader Reader(Data, sizeof(Data));

		for (int32 Expected = 0; Expected <= 3; ++Expected)
		{
			FBitstreamSegment::UE Value;
			Reader.Read(Value);

			TestEqual(*FString::Printf(TEXT("Decoded ue(v) %d"), Expected), static_cast<int32>(Value), Expected);
		}

		TestFalse(TEXT("Four valid codes leave no overrun"), Reader.HasOverrun());
		TestEqual(TEXT("Consumed exactly twelve bits"), static_cast<int32>(Reader.NumBitsRemaining()), 4);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBitstreamReaderExpGolombAtBufferEnd, "System.Plugins.AVCodecs.BitstreamReader.ExpGolombAtBufferEnd", TestFlags)
	bool FBitstreamReaderExpGolombAtBufferEnd::RunTest(const FString& Parameters)
	{
		// A single ue(v) of 0 occupying the first bit of a one byte buffer. The peek runs off the end but the
		// terminator is real, so this has to decode cleanly rather than reporting an overrun.
		uint8			 Data[1] = { 0x80 };
		FBitstreamReader Reader(Data, sizeof(Data));

		FBitstreamSegment::UE Value;
		Reader.Read(Value);

		TestEqual(TEXT("Decoded the last real code"), static_cast<int32>(Value), 0);
		TestFalse(TEXT("A real terminator is not an overrun"), Reader.HasOverrun());
		TestEqual(TEXT("Consumed one bit"), static_cast<int32>(Reader.NumBitsRemaining()), 7);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBitstreamReaderExpGolombNoTerminator, "System.Plugins.AVCodecs.BitstreamReader.ExpGolombNoTerminator", TestFlags)
	bool FBitstreamReaderExpGolombNoTerminator::RunTest(const FString& Parameters)
	{
		// A run of 32 zeros cannot start a valid code. Returning zero with the cursor unmoved would let a caller
		// decode the same bits forever, so the read has to consume the rest of the buffer and report the overrun.
		uint8			 Data[8] = {};
		FBitstreamReader Reader(Data, sizeof(Data));

		FBitstreamSegment::UE Value;
		Reader.Read(Value);

		TestEqual(TEXT("Decodes to zero"), static_cast<int32>(Value), 0);
		TestTrue(TEXT("Missing terminator is flagged"), Reader.HasOverrun());
		TestEqual(TEXT("Cursor consumed the buffer"), static_cast<int32>(Reader.NumBitsRemaining()), 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBitstreamReaderSentinelLoopTerminates, "System.Plugins.AVCodecs.BitstreamReader.SentinelLoopTerminates", TestFlags)
	bool FBitstreamReaderSentinelLoopTerminates::RunTest(const FString& Parameters)
	{
		// The shape of ref_pic_list_modification(): read ue(v) until a sentinel that a zero filled tail never
		// produces. Without the overrun flag this spins on the decode thread against a truncated slice header.
		uint8			 Data[8] = {};
		FBitstreamReader Reader(Data, sizeof(Data));

		constexpr int32 IterationCeiling = 64;

		int32				  Iterations = 0;
		FBitstreamSegment::UE Sentinel;
		do
		{
			Reader.Read(Sentinel);
			++Iterations;
		}
		while (Sentinel != 3 && !Reader.HasOverrun() && Iterations < IterationCeiling);

		TestTrue(TEXT("Loop broke on the overrun"), Reader.HasOverrun());
		TestTrue(TEXT("Loop broke on the first pass, not the ceiling"), Iterations < IterationCeiling);

		return true;
	}
} // namespace UE::AVCodecCore::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
