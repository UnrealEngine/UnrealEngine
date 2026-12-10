// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateWidgetTestHelpers.h"
#include "Widgets/Images/SThrobber.h"

// Tests for the widgets of Widgets/Images: each one drives an image widget into an edge case that used to crash or misbehave,
// and checks that it now behaves sensibly.

/** SCircularThrobber::OnPaint dereferenced a null PieceImage, which Construct and SetPieceImage accept. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateImagesCircularThrobberNullImageTest, "Slate.Images.CircularThrobber.PaintWithNullPieceImage", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateImagesCircularThrobberNullImageTest::RunTest(const FString& Parameters)
{
	TSharedRef<SCircularThrobber> Throbber = SNew(SCircularThrobber);
	Throbber->SetPieceImage(nullptr);
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(Throbber);
	TestTrue(TEXT("Throbber painted"), true);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
