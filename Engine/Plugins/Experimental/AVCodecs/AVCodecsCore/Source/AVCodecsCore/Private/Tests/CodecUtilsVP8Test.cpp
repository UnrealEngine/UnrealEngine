// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Video/CodecUtils/CodecUtilsVP8.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AVCodecCore::VP8::Tests
{
	namespace
	{
		constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter;

		/**
		 * Build the three byte frame tag of the uncompressed data chunk, RFC 6386 section 9.1.
		 * The key frame flag is inverted in the bitstream: zero means key frame.
		 */
		void WriteFrameTag(uint8* OutData, bool bKeyFrame, uint32 FirstPartSize)
		{
			const uint32 FrameTag = (bKeyFrame ? 0u : 1u) | (1u << 4) | (FirstPartSize << 5);

			OutData[0] = static_cast<uint8>(FrameTag & 0xFF);
			OutData[1] = static_cast<uint8>((FrameTag >> 8) & 0xFF);
			OutData[2] = static_cast<uint8>((FrameTag >> 16) & 0xFF);
		}
	} // namespace

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVP8BoolDecoderOverrun, "System.Plugins.AVCodecs.VP8.BoolDecoderOverrun", TestFlags)
	bool FVP8BoolDecoderOverrun::RunTest(const FString& Parameters)
	{
		{
			// The decoder primes itself with two bytes, so an empty partition overruns before a single bool is read.
			uint8		 Data[1] = { 0x00 };
			FBoolDecoder Decoder(Data, 0);

			TestTrue(TEXT("Priming an empty partition overruns"), Decoder.HasOverrun());
		}

		{
			// Two bytes is exactly enough to prime, and no further.
			uint8		 Data[2] = { 0x00, 0x00 };
			FBoolDecoder Decoder(Data, sizeof(Data));

			TestFalse(TEXT("Priming two bytes does not overrun"), Decoder.HasOverrun());

			Decoder.ReadLiteral(32);
			TestTrue(TEXT("Reading past the partition overruns"), Decoder.HasOverrun());
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVP8ParseHeaderRejectsBadInput, "System.Plugins.AVCodecs.VP8.ParseHeaderRejectsBadInput", TestFlags)
	bool FVP8ParseHeaderRejectsBadInput::RunTest(const FString& Parameters)
	{
		// FAVResult logs every error it carries, so the rejection cases below have to be declared or the
		// framework counts them as failures. Plain matching, because the vendor tag reads as a regex class.
		// The counts are exact, which also asserts that each path is reached once and only once.
		AddExpectedErrorPlain(TEXT("Packet is too small to contain a VP8 frame tag [VP8]"), EAutomationExpectedErrorFlags::Contains, 2);
		AddExpectedErrorPlain(TEXT("Packet is too small to contain a VP8 key frame header [VP8]"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedErrorPlain(TEXT("VP8 key frame start code was not 9d 01 2a [VP8]"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedErrorPlain(TEXT("VP8 packet contains no first partition [VP8]"), EAutomationExpectedErrorFlags::Contains, 1);

		Header_t Header;

		TestTrue(TEXT("Null data is rejected"), ParseHeader(nullptr, 32, Header).IsNotSuccess());

		{
			// Under three bytes cannot hold a frame tag.
			uint8 Data[2] = { 0x00, 0x00 };
			TestTrue(TEXT("A packet shorter than the frame tag is rejected"), ParseHeader(Data, sizeof(Data), Header).IsNotSuccess());
		}

		{
			// A key frame needs seven more bytes of start code and dimensions after the tag.
			uint8 Data[9] = {};
			WriteFrameTag(Data, true, 16);

			TestTrue(TEXT("A truncated key frame header is rejected"), ParseHeader(Data, sizeof(Data), Header).IsNotSuccess());
		}

		{
			// Correct length, wrong start code.
			uint8 Data[32] = {};
			WriteFrameTag(Data, true, 16);
			Data[3] = 0x9D;
			Data[4] = 0x01;
			Data[5] = 0x00; // should be 0x2A

			TestTrue(TEXT("A bad start code is rejected"), ParseHeader(Data, sizeof(Data), Header).IsNotSuccess());
		}

		{
			// Valid tag and start code, but nothing after the uncompressed chunk to decode.
			uint8 Data[10] = {};
			WriteFrameTag(Data, true, 0);
			Data[3] = 0x9D;
			Data[4] = 0x01;
			Data[5] = 0x2A;

			TestTrue(TEXT("A key frame with no first partition is rejected"), ParseHeader(Data, sizeof(Data), Header).IsNotSuccess());
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVP8ParseHeaderReadsFrameTag, "System.Plugins.AVCodecs.VP8.ParseHeaderReadsFrameTag", TestFlags)
	bool FVP8ParseHeaderReadsFrameTag::RunTest(const FString& Parameters)
	{
		// A key frame whose first partition is all zeros. The bool decoded fields are not meaningful, but the
		// uncompressed chunk is, and running out of partition part way has to be reported rather than accepted.
		uint8 Data[32] = {};
		WriteFrameTag(Data, true, 22);
		Data[3] = 0x9D;
		Data[4] = 0x01;
		Data[5] = 0x2A;
		Data[6] = 0x00; // width  1280 (0x500), low byte
		Data[7] = 0x05; // width  1280, high byte and horizontal scale
		Data[8] = 0xD0; // height  720 (0x2D0), low byte
		Data[9] = 0x02; // height  720, high byte and vertical scale

		// Asserted rather than discarded: a success result logs nothing, so a regression here would surface as an
		// unexplained log failure instead of a named assertion.
		Header_t Header;
		TestTrue(TEXT("A well formed key frame header parses"), ParseHeader(Data, sizeof(Data), Header).IsSuccess());

		// These come straight out of the uncompressed chunk, so they are valid regardless of how the bool decode went.
		TestEqual(TEXT("Key frame flag is inverted out of the tag"), static_cast<int32>(Header.key_frame), 1);
		TestEqual(TEXT("First partition size"), static_cast<int32>(Header.first_part_size), 22);
		TestEqual(TEXT("Frame width"), static_cast<int32>(Header.FrameWidth), 1280);
		TestEqual(TEXT("Frame height"), static_cast<int32>(Header.FrameHeight), 720);

		return true;
	}
} // namespace UE::AVCodecCore::VP8::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
