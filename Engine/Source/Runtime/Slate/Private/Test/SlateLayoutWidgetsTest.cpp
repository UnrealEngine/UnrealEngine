// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateWidgetTestHelpers.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SGridPanel.h"

// Tests for the widgets of Widgets/Layout: each one drives a widget into an edge case (zero scale, negative slot index, ...)
// that used to crash or misbehave, and checks that it now behaves sensibly.

/** SDPIScaler::OnArrangeChildren divided by the DPI scale without the > 0 guard of ComputeDesiredSize. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutDPIScalerZeroScaleTest, "Slate.Layout.DPIScaler.ZeroScaleArrangesFinite", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutDPIScalerZeroScaleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::WidgetHelpers;
	// SDPIScaler::ComputeDesiredSize already reports a non-positive scale with an ensure (not changed by the fix); ignore it.
	AddExpectedError(TEXT("DPIScaleValue > 0"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);
	TSharedRef<SDPIScaler> Scaler = SNew(SDPIScaler).DPIScale(0.0f)[SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f)];
	FArrangedChildren Arranged(EVisibility::Visible);
	PrepassAndArrange(Scaler, Arranged, FVector2f(100.0f, 100.0f));
	if (TestEqual(TEXT("One child arranged"), Arranged.Num(), 1))
	{
		const FGeometry& ChildGeometry = Arranged[0].Geometry;
		TestTrue(TEXT("Child scale is finite and positive"), FMath::IsFinite(ChildGeometry.Scale) && ChildGeometry.Scale > 0.0f);
		TestTrue(TEXT("Child size is finite"), IsFiniteVector(ChildGeometry.GetLocalSize()));
		// The prepass layout scale must match the scale used to arrange the child.
		TestEqual(TEXT("Prepass layout scale matches the arranged child scale"), static_cast<const SWidget&>(*Scaler).GetRelativeLayoutScale(0, 1.0f), ChildGeometry.Scale);
	}
	return true;
}

/** SGridPanel::Slot/AddSlot passed negative column/row indices straight to the slot, which then indexed the column/row arrays at -1. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutGridPanelNegativeSlotIndexTest, "Slate.Layout.GridPanel.NegativeSlotIndexIsClamped", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutGridPanelNegativeSlotIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::WidgetHelpers;
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel)
		+ SGridPanel::Slot(-1, -2)
		[
			SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f)
		];
	Grid->AddSlot(-3, -1)
	[
		SNew(SBox).WidthOverride(20.0f).HeightOverride(20.0f)
	];

	FArrangedChildren Arranged(EVisibility::Visible);
	PrepassAndArrange(Grid, Arranged);
	TestEqual(TEXT("Both children arranged"), Arranged.Num(), 2);
	TestTrue(TEXT("Desired size is finite"), IsFiniteVector(FVector2f(Grid->GetDesiredSize())));
	return true;
}

/** SGridPanel::GetDesiredRegionSize treated the per-cell sizes as offsets. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutGridPanelDesiredRegionSizeTest, "Slate.Layout.GridPanel.DesiredRegionSizeSumsCells", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutGridPanelDesiredRegionSizeTest::RunTest(const FString& Parameters)
{
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel)
		+ SGridPanel::Slot(0, 0)[SNew(SBox).WidthOverride(10.0f).HeightOverride(5.0f)]
		+ SGridPanel::Slot(1, 0)[SNew(SBox).WidthOverride(20.0f).HeightOverride(5.0f)]
		+ SGridPanel::Slot(2, 0)[SNew(SBox).WidthOverride(30.0f).HeightOverride(5.0f)]
		+ SGridPanel::Slot(0, 1)[SNew(SBox).WidthOverride(10.0f).HeightOverride(7.0f)];
	Grid->SlatePrepass(1.0f);

	const FVector2D Region = Grid->GetDesiredRegionSize(FIntPoint(1, 0), 2, 2);
	TestEqual(TEXT("Region width is the sum of columns 1 and 2"), Region.X, 50.0);
	TestEqual(TEXT("Region height is the sum of rows 0 and 1"), Region.Y, 12.0);
	const FVector2D Whole = Grid->GetDesiredRegionSize(FIntPoint(0, 0), 3, 2);
	TestEqual(TEXT("Whole grid width"), Whole.X, 60.0);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
