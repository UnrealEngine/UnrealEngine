// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for SlateCore accessibility (Widgets/Accessibility): accessible widget data and the widget tracker.

// FAccessibleWidgetData(InAccessibleText, InAccessibleSummaryText) derived AccessibleBehavior from the summary text.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreAccessibleWidgetDataBehaviorTest, "Slate.Core.Accessibility.AccessibleWidgetData.Behavior", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreAccessibleWidgetDataBehaviorTest::RunTest(const FString& Parameters)
{
	const FAccessibleWidgetData TextOnly(TAttribute<FText>(FText::FromString(TEXT("Accessible text"))));
	TestTrue(TEXT("Accessible text only: the behavior is Custom"), TextOnly.AccessibleBehavior == EAccessibleBehavior::Custom);
	TestTrue(TEXT("Accessible text only: the summary behavior is Auto"), TextOnly.AccessibleSummaryBehavior == EAccessibleBehavior::Auto);

	const FAccessibleWidgetData SummaryOnly(TAttribute<FText>(), TAttribute<FText>(FText::FromString(TEXT("Summary"))));
	TestTrue(TEXT("Summary text only: the behavior is NotAccessible"), SummaryOnly.AccessibleBehavior == EAccessibleBehavior::NotAccessible);
	TestTrue(TEXT("Summary text only: the summary behavior is Custom"), SummaryOnly.AccessibleSummaryBehavior == EAccessibleBehavior::Custom);
	return true;
}

// FTrackedMetaData / FSlateWidgetTracker::RemoveTrackedWidget skipped the removal when Slate.EnableSlateWidgetTracker
// was turned off after the widget was tracked, leaving a dangling widget pointer in the tracker.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreWidgetTrackerDisabledRemovalTest, "Slate.Core.Accessibility.WidgetTracker.RemovesWidgetWhenDisabled", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreWidgetTrackerDisabledRemovalTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	FScopedIntConsoleVariable TrackerCVar(TEXT("Slate.EnableSlateWidgetTracker"), 1);
	if (!TestNotNull(TEXT("Slate.EnableSlateWidgetTracker exists"), TrackerCVar.Variable))
	{
		return false;
	}
	if (!FSlateWidgetTracker::Get().IsEnabled())
	{
		AddInfo(TEXT("Slate.EnableSlateWidgetTracker could not be enabled (set with a higher priority); skipping."));
		return true;
	}

	const FName Tag(TEXT("SlateCoreWidgetTrackerTestTag"));
	auto CountTracked = [&Tag](const SWidget* InWidget)
	{
		int32 Count = 0;
		FSlateWidgetTracker::Get().ForEachTrackedWidget(Tag, [InWidget, &Count](const SWidget* Tracked)
		{
			if (Tracked == InWidget)
			{
				++Count;
			}
		});
		return Count;
	};

	const SWidget* StaleWidgetPtr = nullptr;
	{
		TSharedPtr<SVerticalBox> Widget = SNew(SVerticalBox);
		StaleWidgetPtr = Widget.Get();
		Widget->AddMetadata(MakeShared<FTrackedMetaData>(Widget.Get(), Tag));
		TestEqual(TEXT("The widget is tracked once"), CountTracked(StaleWidgetPtr), 1);

		// Disable the tracker, then destroy the widget.
		TrackerCVar.Set(0);
		if (FSlateWidgetTracker::Get().IsEnabled())
		{
			AddInfo(TEXT("Slate.EnableSlateWidgetTracker could not be disabled (set with a higher priority); skipping."));
			return true;
		}
		Widget.Reset();
	}

	TrackerCVar.Set(1);
	const int32 NumStale = CountTracked(StaleWidgetPtr);
	TestEqual(TEXT("The destroyed widget is no longer tracked after re-enabling the tracker"), NumStale, 0);

	// Clean up the singleton so that a failure does not leak a dangling pointer into other tests.
	if (NumStale != 0)
	{
		FSlateWidgetTracker::Get().RemoveTrackedWidget(StaleWidgetPtr);
	}

	return true;
}

#endif // WITH_AUTOMATION_WORKER
