// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "AIAssistantLog.h"
#include "AIAssistantSlateQuerierTestHarness.h"
#include "AIAssistantSlateQuerierUtilsTypeSearch.h"

#if WITH_DEV_AUTOMATION_TESTS

// NOTE: Currently does not fully cover all the type-searching Utility functionality, that will be coming
// soon, along with more test UI harness infrastructure for testing more complex Slate UI such as Menus and
// Toolbars.

using namespace UE::AIAssistant::SlateQuerier;

BEGIN_DEFINE_SPEC(
	FAIAssistantSlateQuerierTypeSearchSpec,
	"AIAssistant.Assistant.SlateQuerier.Utils.TypeSearch",
	SlateQuerierTestFlags)
END_DEFINE_SPEC(FAIAssistantSlateQuerierTypeSearchSpec)

void FAIAssistantSlateQuerierTypeSearchSpec::Define()
{
	Describe(TEXT("FindChildWidgetOfType"), [this]
	{
		It(TEXT("finds a child of the requested type and nothing for an absent type"), [this]
		{
			FSlateTestHarness TestHarness(SNew(STestWidget));

			TSharedPtr<SWidget> ChildWidget = Utility::FindChildWidgetOfType(
				TestHarness.TestWidget->SimpleButton, "STextBlock");
			if (!TestTrue(TEXT("Button's child text widget found"), ChildWidget.IsValid()))
			{
				return;
			}
			TestTrue(TEXT("Button's child text is text"), ChildWidget->GetType() == "STextBlock");

			ChildWidget =
				Utility::FindChildWidgetOfType(TestHarness.TestWidget->TextBlock, "SButton");
			TestFalse(TEXT("Text does not have child Button widget"), ChildWidget.IsValid());
		});
	});

	Describe(TEXT("FindChildWidgetsOfType"), [this]
	{
		It(TEXT("finds every child of the requested type"), [this]
		{
			FSlateTestHarness TestHarness(SNew(STestWidget));

			TArray<TSharedRef<SWidget>> FoundWidgets;

			Utility::FindChildWidgetsOfType(FoundWidgets, TestHarness.TestWidget, "STextBlock");
			TestTrue(TEXT("Find multiple text widgets"), FoundWidgets.Num() > 1);

			FoundWidgets.Empty();
			Utility::FindChildWidgetsOfType(FoundWidgets, TestHarness.TestWidget, "SCheckBox");
			TestTrue(TEXT("Find single checkbox widget"), FoundWidgets.Num() == 1);

			FoundWidgets.Empty();
			Utility::FindChildWidgetsOfType(FoundWidgets, TestHarness.TestWidget, "SNonExistent");
			TestTrue(TEXT("Find zero nonexistent widget"), FoundWidgets.Num() == 0);
		});
	});

	Describe(TEXT("FindClosestWidgetPtrOfType"), [this]
	{
		It(TEXT("returns the nearest ancestor of the requested type"), [this]
		{
			FSlateTestHarness TestHarness(SNew(STestWidget));

			TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->CheckBoxButton);

			TSharedPtr<SWidget> FoundWidget = Utility::FindClosestWidgetPtrOfType(
				TestHarness.WidgetPath, "SHorizontalBox");
			TestTrue(TEXT("Closest widget test finds inner widget"),
					 FoundWidget == TestHarness.TestWidget->InnerHBox);
			TestFalse(TEXT("Closest widget test does not find outer widget"),
					 FoundWidget == TestHarness.TestWidget->OuterHBox);
		});
	});

	Describe(TEXT("FindFirstWidgetPtrOfType"), [this]
	{
		It(TEXT("returns the outermost ancestor of the requested type"), [this]
		{
			FSlateTestHarness TestHarness(SNew(STestWidget));

			TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->CheckBoxButton);

			TSharedPtr<SWidget> FoundWidget = Utility::FindFirstWidgetPtrOfType(
				TestHarness.WidgetPath, "SHorizontalBox");
			TestTrue(TEXT("First widget test finds outer widget"),
					 FoundWidget == TestHarness.TestWidget->OuterHBox);
			TestFalse(TEXT("First widget test does not find inner widget"),
					 FoundWidget == TestHarness.TestWidget->InnerHBox);
		});
	});
}

#endif	// WITH_DEV_AUTOMATION_TESTS
