// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "NDITimecode.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNDITimecodeConversionTest, "System.Plugins.NDIMedia.Timecode.Conversion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNDITimecodeConversionTest::RunTest(const FString& Parameters)
{
	using UE::NDIMedia::ToNDITimecode;

	TestEqual(TEXT("Zero is zero"), ToNDITimecode(FTimecode(0, 0, 0, 0, false), FFrameRate(30, 1)), int64(0));

	// 4 frames of 333,333 ticks (1/30 s truncated to 100 ns), plus 3 s, 2 min and 1 h.
	TestEqual(TEXT("Non-drop-frame timecode counts each field"), ToNDITimecode(FTimecode(1, 2, 3, 4, false), FFrameRate(30, 1)), int64(37231333332));

	// Drop-frame 00:01:00;02 is frame 1800, because ;00 and ;01 are skipped at minute 1.
	// At 30000/1001 fps that is 60.06 s.
	TestEqual(TEXT("Drop-frame timecode skips the dropped frame numbers"), ToNDITimecode(FTimecode(0, 1, 0, 2, true), FFrameRate(30000, 1001)), int64(600600000));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
