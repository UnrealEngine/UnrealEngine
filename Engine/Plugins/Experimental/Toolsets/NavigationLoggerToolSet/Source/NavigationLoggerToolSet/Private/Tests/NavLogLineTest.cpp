// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogLine.h"
#include "NavLogTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogLineFocusTest,
	"SlateNav.LogLine.Focus", NavLogTest::Flags)

bool FNavLogLineFocusTest::RunTest(const FString&)
{
	FNavLogRecord R;
	R.EventType = ENavLogEventType::FocusReceived;
	R.UserIndex = 0;
	R.FocusCause = TEXT("SetDirectly");
	R.FrameCounter = 4198;
	R.OldWidget.DebugName = TEXT("Carousel");
	R.NewWidget.DebugName = TEXT("FocusButton");
	const FString Line = NavLogLine::FormatLogLine(R);
	TestTrue(TEXT("Prefixed"), Line.StartsWith(TEXT("[SlateNav] ")));
	TestTrue(TEXT("Has event"), Line.Contains(TEXT("FocusReceived")));
	TestTrue(TEXT("Has cause"), Line.Contains(TEXT("cause=SetDirectly")));
	TestTrue(TEXT("Has to widget"), Line.Contains(TEXT("FocusButton")));
	TestFalse(TEXT("Single line"), Line.Contains(TEXT("\n")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogLineNavTest,
	"SlateNav.LogLine.Nav", NavLogTest::Flags)

bool FNavLogLineNavTest::RunTest(const FString&)
{
	FNavLogRecord R;
	R.EventType = ENavLogEventType::AttemptNavigation;
	R.NavDirection = TEXT("Down");
	R.NavGenesis = TEXT("Keyboard");
	const FString Line = NavLogLine::FormatLogLine(R);
	TestTrue(TEXT("Has event"), Line.Contains(TEXT("AttemptNavigation")));
	TestTrue(TEXT("Has dir"), Line.Contains(TEXT("dir=Down")));
	TestFalse(TEXT("Single line"), Line.Contains(TEXT("\n")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogLineInputTest,
	"SlateNav.LogLine.Input", NavLogTest::Flags)

bool FNavLogLineInputTest::RunTest(const FString&)
{
	FNavLogRecord R;
	R.EventType = ENavLogEventType::Input;
	R.InputEventName = TEXT("KeyDown");
	R.KeyName = FName(TEXT("Gamepad_FaceButton_Bottom"));
	R.HandlerWidget.DebugName = TEXT("SomeButton");
	const FString Line = NavLogLine::FormatLogLine(R);
	TestTrue(TEXT("Has event"), Line.Contains(TEXT("Input")));
	TestTrue(TEXT("Has key"), Line.Contains(TEXT("Gamepad_FaceButton_Bottom")));
	TestTrue(TEXT("Has handler"), Line.Contains(TEXT("SomeButton")));
	TestFalse(TEXT("Single line"), Line.Contains(TEXT("\n")));
	return true;
}
#endif
