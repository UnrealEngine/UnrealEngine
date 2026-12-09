// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Video/CodecUtils/CodecUtilsAV1.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AVCodecCore::AV1::Tests
{
	namespace
	{
		constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter;

		// obu_header() packs [forbidden][type:4][extension][has_size][reserved], most significant bit first.
		constexpr uint8 MakeObuHeaderByte(EObuType Type)
		{
			return static_cast<uint8>((static_cast<uint8>(Type) << 3) | 0x02);
		}
	} // namespace

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAV1ReadLeb128, "System.Plugins.AVCodecs.AV1.ReadLeb128", TestFlags)
	bool FAV1ReadLeb128::RunTest(const FString& Parameters)
	{
		// FAVResult logs every error it carries, so the rejection cases below have to be declared or the
		// framework counts them as failures. Plain matching, because the vendor tag reads as a regex class.
		// The counts are exact, which also asserts that each path is reached once and only once.
		AddExpectedErrorPlain(TEXT("leb128 exceeded 8 bytes [AV1]"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedErrorPlain(TEXT("Ran out of data reading a leb128 [AV1]"), EAutomationExpectedErrorFlags::Contains, 1);

		{
			uint8			 Data[1] = { 0x00 };
			FBitstreamReader Reader(Data, sizeof(Data));

			uint64 Value = MAX_uint64;
			TestTrue(TEXT("Single byte zero parses"), ReadLeb128(Reader, Value).IsSuccess());
			TestEqual(TEXT("Single byte zero"), static_cast<int32>(Value), 0);
		}

		{
			uint8			 Data[2] = { 0x80, 0x01 };
			FBitstreamReader Reader(Data, sizeof(Data));

			uint64 Value = 0;
			TestTrue(TEXT("Two byte value parses"), ReadLeb128(Reader, Value).IsSuccess());
			TestEqual(TEXT("Two byte value"), static_cast<int32>(Value), 128);
		}

		{
			uint8			 Data[3] = { 0xE5, 0x8E, 0x26 };
			FBitstreamReader Reader(Data, sizeof(Data));

			uint64 Value = 0;
			TestTrue(TEXT("Three byte value parses"), ReadLeb128(Reader, Value).IsSuccess());
			TestEqual(TEXT("Three byte value"), static_cast<int32>(Value), 624485);
		}

		{
			// Nine continuation bytes. The spec caps a leb128 at eight, so this has to be rejected rather than
			// shifting past the width of the accumulator.
			uint8			 Data[9] = { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
			FBitstreamReader Reader(Data, sizeof(Data));

			uint64 Value = 0;
			TestTrue(TEXT("Over long leb128 is rejected"), ReadLeb128(Reader, Value).IsNotSuccess());
		}

		{
			// Continuation bit set with nothing following it.
			uint8			 Data[1] = { 0x80 };
			FBitstreamReader Reader(Data, sizeof(Data));

			uint64 Value = 0;
			TestTrue(TEXT("Truncated leb128 is rejected"), ReadLeb128(Reader, Value).IsNotSuccess());
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAV1ReadUvlc, "System.Plugins.AVCodecs.AV1.ReadUvlc", TestFlags)
	bool FAV1ReadUvlc::RunTest(const FString& Parameters)
	{
		const uint8 Encoded[3] = { 0x80, 0x40, 0x60 }; // 1, 01|0, 01|1
		const int32 Expected[3] = { 0, 1, 2 };

		for (int32 Index = 0; Index < 3; ++Index)
		{
			uint8			 Data[1] = { Encoded[Index] };
			FBitstreamReader Reader(Data, sizeof(Data));

			uint32 Value = MAX_uint32;
			TestTrue(TEXT("uvlc parses"), ReadUvlc(Reader, Value).IsSuccess());
			TestEqual(*FString::Printf(TEXT("Decoded uvlc %d"), Expected[Index]), static_cast<int32>(Value), Expected[Index]);
		}

		{
			// Thirty two zeros with no terminator. The spec defines this as the maximum value rather than an error.
			uint8			 Data[4] = {};
			FBitstreamReader Reader(Data, sizeof(Data));

			uint32 Value = 0;
			TestTrue(TEXT("Unterminated uvlc parses"), ReadUvlc(Reader, Value).IsSuccess());
			TestTrue(TEXT("Unterminated uvlc saturates"), Value == MAX_uint32);
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAV1ReadNs, "System.Plugins.AVCodecs.AV1.ReadNs", TestFlags)
	bool FAV1ReadNs::RunTest(const FString& Parameters)
	{
		{
			// ns(1) is defined to read no bits at all.
			uint8			 Data[1] = { 0xFF };
			FBitstreamReader Reader(Data, sizeof(Data));

			TestEqual(TEXT("ns(1) is always zero"), static_cast<int32>(ReadNs(Reader, 1)), 0);
			TestEqual(TEXT("ns(1) consumes nothing"), static_cast<int32>(Reader.NumBitsRemaining()), 8);
		}

		// ns(3) codes 0 in one bit and 1 and 2 in two, so the short code has to not consume the extra bit.
		const uint8 Encoded[3] = { 0x00, 0x80, 0xC0 };
		const int32 Expected[3] = { 0, 1, 2 };
		const int32 BitsUsed[3] = { 1, 2, 2 };

		for (int32 Index = 0; Index < 3; ++Index)
		{
			uint8			 Data[1] = { Encoded[Index] };
			FBitstreamReader Reader(Data, sizeof(Data));

			TestEqual(*FString::Printf(TEXT("Decoded ns(3) %d"), Expected[Index]), static_cast<int32>(ReadNs(Reader, 3)), Expected[Index]);
			TestEqual(TEXT("ns(3) consumed the right width"), static_cast<int32>(Reader.NumBitsRemaining()), 8 - BitsUsed[Index]);
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAV1ParseTemporalUnitRejectsBadInput, "System.Plugins.AVCodecs.AV1.ParseTemporalUnitRejectsBadInput", TestFlags)
	bool FAV1ParseTemporalUnitRejectsBadInput::RunTest(const FString& Parameters)
	{
		// A frame header that fails to parse logs twice: once for the reason from ParseFrameHeader, and once
		// for ParseTemporalUnit abandoning the unit. The inner result is destroyed before the test can see it,
		// so both have to be declared here rather than handled at the call site.
		AddExpectedErrorPlain(TEXT("Packet contained no data [AV1]"), EAutomationExpectedErrorFlags::Contains, 2);
		AddExpectedErrorPlain(TEXT("OBU payload extends past the end of the packet [AV1]"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedErrorPlain(TEXT("No sequence header has been seen yet [AV1]"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedErrorPlain(TEXT("Failed to parse a frame header [AV1]"), EAutomationExpectedErrorFlags::Contains, 1);

		SequenceHeader_t	  Sequence;
		ReferenceFrameState_t RefState;
		FrameHeader_t		  Header;

		TestTrue(TEXT("Null data is rejected"), ParseTemporalUnit(nullptr, 16, Sequence, RefState, Header).IsNotSuccess());

		{
			uint8 Data[1] = { 0x00 };
			TestTrue(TEXT("Zero size is rejected"), ParseTemporalUnit(Data, 0, Sequence, RefState, Header).IsNotSuccess());
		}

		{
			// A frame header OBU claiming a payload far larger than the packet.
			uint8 Data[3] = { MakeObuHeaderByte(EObuType::FrameHeader), 0x7F, 0x00 };
			TestTrue(TEXT("Payload past the end is rejected"), ParseTemporalUnit(Data, sizeof(Data), Sequence, RefState, Header).IsNotSuccess());
		}

		{
			// A frame header before any sequence header cannot be parsed, and must not be guessed at.
			uint8 Data[3] = { MakeObuHeaderByte(EObuType::FrameHeader), 0x01, 0x00 };
			TestTrue(TEXT("Frame header without a sequence header is rejected"), ParseTemporalUnit(Data, sizeof(Data), Sequence, RefState, Header).IsNotSuccess());
			TestFalse(TEXT("No quantizer is reported"), Header.bHasQuantizationParams);
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAV1ParseTemporalUnitWalksObus, "System.Plugins.AVCodecs.AV1.ParseTemporalUnitWalksObus", TestFlags)
	bool FAV1ParseTemporalUnitWalksObus::RunTest(const FString& Parameters)
	{
		// Both cases below assert that a unit carrying no frame header warns rather than errors, so the warning
		// is the thing under test. Declared at Warning, which also covers a run configured to elevate warnings.
		AddExpectedMessagePlain(TEXT("Packet contained no frame header carrying a quantizer [AV1]"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

		SequenceHeader_t	  Sequence;
		ReferenceFrameState_t RefState;
		FrameHeader_t		  Header;

		{
			// A temporal delimiter on its own carries no frame, so this is a warning rather than an error.
			uint8			Data[2] = { MakeObuHeaderByte(EObuType::TemporalDelimiter), 0x00 };
			const FAVResult Result = ParseTemporalUnit(Data, sizeof(Data), Sequence, RefState, Header);

			TestTrue(TEXT("A unit with no frame header warns"), Result.IsWarning());
			TestFalse(TEXT("No quantizer is reported"), Header.bHasQuantizationParams);
		}

		{
			// Padding and tile list OBUs are skipped by size, so the walk has to reach the end without stalling.
			uint8 Data[8] = {
				MakeObuHeaderByte(EObuType::TemporalDelimiter), 0x00,
				MakeObuHeaderByte(EObuType::Padding), 0x02, 0x00, 0x00,
				MakeObuHeaderByte(EObuType::TileList), 0x00
			};

			const FAVResult Result = ParseTemporalUnit(Data, sizeof(Data), Sequence, RefState, Header);
			TestTrue(TEXT("Unrecognised OBUs are skipped, not failed on"), Result.IsWarning());
		}

		return true;
	}
} // namespace UE::AVCodecCore::AV1::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
