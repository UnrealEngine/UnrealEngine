// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "AIAssistantSlateQuerierTestHarness.h"

#include "AIAssistantSlateQuerierUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant::SlateQuerier;

BEGIN_DEFINE_SPEC(
	FAIAssistantSlateQuerierUtilsSpec,
	"AIAssistant.Assistant.SlateQuerier.Utils",
	SlateQuerierTestFlags)
END_DEFINE_SPEC(FAIAssistantSlateQuerierUtilsSpec)

void FAIAssistantSlateQuerierUtilsSpec::Define()
{
	Describe(TEXT("FindChildWidgetWithText"), [this]
	{
		It(TEXT("finds non-empty text under a widget"), [this]
		{
			FSlateTestHarness TestHarness(SNew(STestWidget));

			TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget);
			FText FoundText = Utility::FindChildWidgetWithText(TestHarness.TestWidget);
			TestFalse(TEXT("Find non-empty child text in widget"), FoundText.IsEmpty());
		});
	});

	Describe(TEXT("FindTextUnderCursor"), [this]
	{
		It(TEXT("finds the text of the text block under the cursor"), [this]
		{
			FSlateTestHarness TestHarness(SNew(STestWidget));

			TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->TextBlock);
			FText FoundText = Utility::FindTextUnderCursor(TestHarness.WidgetPath);
			TestFalse(TEXT("Identify text block under cursor"), FoundText.IsEmpty());
		});
	});
}

#endif	// WITH_DEV_AUTOMATION_TESTS
