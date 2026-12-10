// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for children containers and widget paths (Layout/).

/** TPanelChildren::Remove must take the slot out of the array before destroying it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCorePanelChildrenRemoveTest, "Slate.Core.Layout.PanelChildren.RemoveDestroysSlotOutsideOfArray", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCorePanelChildrenRemoveTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<SWidget> Owner = SNew(STestFixedSizeLeafWidget);
	TPanelChildren<FTestProbeSlot> Children(&Owner.Get());

	TSharedRef<SWidget> WidgetA = SNew(STestFixedSizeLeafWidget);
	TSharedRef<SWidget> WidgetB = SNew(STestFixedSizeLeafWidget);
	FTestProbeSlot* SlotA = nullptr;
	Children.AddSlot(MoveTemp(FTestProbeSlot::FSlotArguments(MakeUnique<FTestProbeSlot>()).Expose(SlotA)[WidgetA]));
	Children.AddSlot(MoveTemp(FTestProbeSlot::FSlotArguments(MakeUnique<FTestProbeSlot>())[WidgetB]));

	int32 NumWhenDestroyed = INDEX_NONE;
	bool bOtherSlotsValidWhenDestroyed = false;
	SlotA->OnDestroyed = [&Children, &NumWhenDestroyed, &bOtherSlotsValidWhenDestroyed, WidgetB]()
		{
			// A slot destructor (or the destructor of its widget) can query the owning children.
			NumWhenDestroyed = Children.Num();
			bOtherSlotsValidWhenDestroyed = Children.Num() == 1 && Children.GetChildAt(0) == WidgetB;
		};

	const int32 RemovedIndex = Children.Remove(WidgetA);
	TestEqual(TEXT("The widget was found at index 0"), RemovedIndex, 0);
	TestEqual(TEXT("The slot is not in the children anymore when it is destroyed"), NumWhenDestroyed, 1);
	TestTrue(TEXT("Only valid slots are visible from the slot destructor"), bOtherSlotsValidWhenDestroyed);
	TestEqual(TEXT("One child is left"), Children.Num(), 1);

	Children.Empty();
	return true;
}

/** TOneDynamicChild must not expose a child when the active index is out of range. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreOneDynamicChildOutOfRangeTest, "Slate.Core.Layout.OneDynamicChild.OutOfRangeIndex", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreOneDynamicChildOutOfRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<SWidget> Owner = SNew(STestFixedSizeLeafWidget);
	TPanelChildren<FTestProbeSlot> AllChildren(&Owner.Get());
	TSharedRef<SWidget> WidgetA = SNew(STestFixedSizeLeafWidget);
	TSharedRef<SWidget> WidgetB = SNew(STestFixedSizeLeafWidget);
	AllChildren.AddSlot(MoveTemp(FTestProbeSlot::FSlotArguments(MakeUnique<FTestProbeSlot>())[WidgetA]));
	AllChildren.AddSlot(MoveTemp(FTestProbeSlot::FSlotArguments(MakeUnique<FTestProbeSlot>())[WidgetB]));

	TAttribute<int32> ActiveIndex = 1;
	TOneDynamicChild<FTestProbeSlot> OneChild(&Owner.Get(), &AllChildren, &ActiveIndex);
	TestEqual(TEXT("A valid index exposes one child"), OneChild.Num(), 1);
	if (OneChild.Num() == 1)
	{
		TestTrue(TEXT("A valid index exposes the active child"), OneChild.GetChildAt(0) == WidgetB);
	}

	ActiveIndex = 5;
	TestEqual(TEXT("An out of range index exposes no child"), OneChild.Num(), 0);
	int32 NumVisited = 0;
	OneChild.ForEachWidget([&NumVisited](SWidget&) { ++NumVisited; });
	TestEqual(TEXT("ForEachWidget visits no child for an out of range index"), NumVisited, 0);

	ActiveIndex = INDEX_NONE;
	TestEqual(TEXT("A negative index exposes no child"), OneChild.Num(), 0);

	AllChildren.Empty();
	return true;
}

/** FWidgetPath built without pointer positions must not read out of bounds. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreWidgetPathVirtualPointerTest, "Slate.Core.Layout.WidgetPath.VirtualPointerPositionWithoutPointers", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreWidgetPathVirtualPointerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<SWidget> Widget = SNew(STestFixedSizeLeafWidget);
	FArrangedChildren ArrangedChildren(EVisibility::Visible);
	ArrangedChildren.AddWidget(FArrangedWidget(Widget, FGeometry()));
	const FWidgetPath Path(TSharedPtr<SWindow>(), ArrangedChildren);

	TestEqual(TEXT("The path has one widget"), Path.Widgets.Num(), 1);
	const TOptional<FVirtualPointerPosition> Position = Path.GetVirtualPointerPosition(Path.Widgets.Num() - 1);
	TestFalse(TEXT("No virtual pointer position for a path built from arranged children"), Position.IsSet());
	return true;
}

#endif // WITH_AUTOMATION_WORKER
