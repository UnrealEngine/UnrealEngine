// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "Framework/Text/TextLayout.h"
#include "SlateWidgetTestHelpers.h"
#include "Widgets/Text/SMultiLineEditableText.h"

// Tests for the widgets of Widgets/Text: each one drives a text widget into an edge case that used to crash or misbehave,
// and checks that it now behaves sensibly.

namespace UE::Slate::Test::TextWidgets
{
	FString NormalizeLineEndings(const FText& InText)
	{
		return InText.ToString().Replace(TEXT("\r\n"), TEXT("\n"));
	}
}

/**
 * SelectText did not validate its locations; out-of-range locations later indexed the line models out of bounds.
 * A location on a line that does not exist is ignored (and clears the selection), an offset out of its line is clamped to the line.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateTextMultiLineEditableTextSelectOutOfRangeTest, "Slate.Text.MultiLineEditableText.SelectTextOutOfRange", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateTextMultiLineEditableTextSelectOutOfRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::TextWidgets;
	TSharedRef<SMultiLineEditableText> EditableText = SNew(SMultiLineEditableText).Text(FText::FromString(TEXT("AB\nCD")));
	// The text layout is (re)built during the prepass, so prepass before selecting.
	EditableText->SlatePrepass(1.0f);

	EditableText->SelectText(FTextLocation(10, 0), FTextLocation(12, 3));
	EditableText->DeleteSelectedText();
	TestEqual(TEXT("Text unchanged after a selection on lines that do not exist"), NormalizeLineEndings(EditableText->GetPlainText()), FString(TEXT("AB\nCD")));

	EditableText->SelectText(FTextLocation(0, 0), FTextLocation(0, 1));
	EditableText->SelectText(FTextLocation(5, 0), FTextLocation(5, 1));
	EditableText->DeleteSelectedText();
	TestEqual(TEXT("A selection on a line that does not exist clears the previous selection"), NormalizeLineEndings(EditableText->GetPlainText()), FString(TEXT("AB\nCD")));

	EditableText->SelectText(FTextLocation(1, 1), FTextLocation(1, 99));
	EditableText->DeleteSelectedText();
	TestEqual(TEXT("An offset past the end of the line is clamped to the end of the line"), NormalizeLineEndings(EditableText->GetPlainText()), FString(TEXT("AB\nC")));

	EditableText->SelectText(FTextLocation(0, 0), FTextLocation(0, 1));
	EditableText->DeleteSelectedText();
	TestEqual(TEXT("A valid selection still works"), NormalizeLineEndings(EditableText->GetPlainText()), FString(TEXT("B\nC")));
	return true;
}

#endif // WITH_AUTOMATION_WORKER
