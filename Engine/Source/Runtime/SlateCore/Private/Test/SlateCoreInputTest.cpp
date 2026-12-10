// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for the hit test grid and input events (Input/).

/** RemoveWidget must tolerate widgets added while the grid had no cells. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreHittestGridRemoveWidgetWithoutCellsTest, "Slate.Core.Input.HittestGrid.RemoveWidgetAddedWithoutCells", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreHittestGridRemoveWidgetWithoutCellsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<SWidget> Widget = SNew(STestFixedSizeLeafWidget);
	FHittestGrid Grid;
	Grid.SetHittestArea(FVector2f::ZeroVector, FVector2f::ZeroVector);
	Grid.AddWidget(&Widget.Get(), 0, 0, FSlateInvalidationWidgetSortOrder());
	Grid.RemoveWidget(&Widget.Get());
	// Removing again is a no-op.
	Grid.RemoveWidget(&Widget.Get());
	return true;
}

/** FindGeometry on an input event that was not routed by Slate must not dereference the missing event path. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreFindGeometryWithoutEventPathTest, "Slate.Core.Input.Events.FindGeometryWithoutEventPath", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreFindGeometryWithoutEventPathTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	// The fixed code reports the misuse with an ensure (only once per session).
	AddExpectedEnsure(*this);
	AddExpectedError(TEXT("no event path"), EAutomationExpectedErrorFlags::Contains, -1);

	TSharedRef<SWidget> Widget = SNew(STestFixedSizeLeafWidget);
	FPointerEvent PointerEvent;
	const FGeometry Geometry = PointerEvent.FindGeometry(Widget);
	TestEqual(TEXT("The returned geometry is the null widget geometry"), Geometry.GetLocalSize(), FArrangedWidget::GetNullWidget().Geometry.GetLocalSize());
	return true;
}

#endif // WITH_AUTOMATION_WORKER
