// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaIOCoreEncodeTime.h"
#include "Misc/AutomationTest.h"

// Exercise the production CPU timecode encoder. GPU r210 conversion shaders require
// separate render/readback coverage; these tests do not validate shader packing or decoding.
namespace UE::MediaIOTests
{
	class FR210TimeEncoder : public FMediaIOCoreEncodeTime
	{
	public:
		FR210TimeEncoder(void* InBuffer, uint32 InPitch, uint32 InWidth, uint32 InHeight)
			: FMediaIOCoreEncodeTime(EMediaIOCoreEncodePixelFormat::R210, InBuffer, InPitch, InWidth, InHeight)
		{
		}

		using FMediaIOCoreEncodeTime::SetPixel;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMediaIOR210EncoderTest, "Plugins.MediaIO.R210.TimecodeEncoder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMediaIOR210EncoderTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Sentinel = 0xDEADBEEF;
	// Two pixels per row with two words of padding and guards before/after the image.
	uint32 Buffer[] = { Sentinel, Sentinel, Sentinel, Sentinel, Sentinel, Sentinel, Sentinel, Sentinel, Sentinel, Sentinel };
	UE::MediaIOTests::FR210TimeEncoder Encoder(Buffer + 1, 4 * sizeof(uint32), 2, 2);
	Encoder.SetPixel(0, 0, false);
	Encoder.SetPixel(1, 0, true);
	Encoder.SetPixel(0, 1, true);
	Encoder.SetPixel(1, 1, false);

	// Known wire bytes: black = 04 01 00 40, white = 3C 0F 03 C0.
	// Compare bytes directly instead of duplicating the production packing algorithm.
	const uint8 Black[] = { 0x04, 0x01, 0x00, 0x40 };
	const uint8 White[] = { 0x3C, 0x0F, 0x03, 0xC0 };
	TestTrue(TEXT("Legal black wire bytes"), FMemory::Memcmp(Buffer + 1, Black, sizeof(Black)) == 0);
	TestTrue(TEXT("Legal white wire bytes"), FMemory::Memcmp(Buffer + 2, White, sizeof(White)) == 0);
	TestTrue(TEXT("Second-row white respects pitch"), FMemory::Memcmp(Buffer + 5, White, sizeof(White)) == 0);
	TestTrue(TEXT("Second-row black respects pitch"), FMemory::Memcmp(Buffer + 6, Black, sizeof(Black)) == 0);

	Encoder.SetPixel(2, 0, true);
	Encoder.SetPixel(0, 2, true);
	for (const int32 Index : { 0, 3, 4, 7, 8, 9 })
	{
		TestEqual(FString::Printf(TEXT("Guard/padding word %d remains untouched"), Index), Buffer[Index], Sentinel);
	}
	return true;
}
