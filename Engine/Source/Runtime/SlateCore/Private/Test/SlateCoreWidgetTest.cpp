// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for SWidget and the core panels (Widgets/): metadata, child geometry, declarative arguments and drag and drop in a vertical box.

// RemoveMetaData<T>() kept a reference to MetaData[Index] across RemoveAtSwap and passed it to OnRemovedMetadata.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreWidgetRemoveMetaDataTest, "Slate.Core.Widget.RemoveMetaDataNotifiesRemovedEntry", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreWidgetRemoveMetaDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	if (!FSlateApplicationBase::IsInitialized())
	{
		AddWarning(TEXT("Slate is not initialized."));
		return true;
	}

	TSharedRef<STestLeafWidget> Widget = SNew(STestLeafWidget);
	Widget->SetToolTipText(FText::FromString(TEXT("Tooltip")));
	const TSharedRef<FTagMetaData> Tag = MakeShared<FTagMetaData>(TEXT("SlateCoreWidgetTestTag"));
	Widget->AddMetadata(Tag); // The tag is after the tooltip metadata, so RemoveAtSwap moves it into the tooltip's slot.

	Widget->RemovedMetaData.Reset();
	Widget->SetToolTipText(TAttribute<FText>()); // Removes the tooltip metadata through RemoveMetaData<FSlateToolTipMetaData>().

	if (TestEqual(TEXT("One metadata was reported as removed"), Widget->RemovedMetaData.Num(), 1))
	{
		TestFalse(TEXT("The metadata reported as removed is not the tag metadata that is still on the widget"), Widget->RemovedMetaData[0]->IsOfType<FTagMetaData>());
	}
	TSharedPtr<FTagMetaData> RemainingTag = Widget->GetMetaData<FTagMetaData>();
	TestTrue(TEXT("The tag metadata is still on the widget"), RemainingTag.Get() == &Tag.Get());
	TestFalse(TEXT("The tooltip was removed"), Widget->GetToolTip().IsValid());
	return true;
}

// SDragAndDropVerticalBox::OnDrop called Children.Move with an unvalidated dragged slot index.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreDragAndDropVerticalBoxInvalidDropIndexTest, "Slate.Core.Widget.DragAndDropVerticalBox.InvalidDropIndex", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreDragAndDropVerticalBoxInvalidDropIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<STestLeafWidget> FirstChild = SNew(STestLeafWidget).DesiredSize(FVector2D(100.f, 50.f));
	TSharedRef<STestLeafWidget> SecondChild = SNew(STestLeafWidget).DesiredSize(FVector2D(100.f, 50.f));

	TSharedPtr<SDragAndDropVerticalBox> Box;
	int32 NumAcceptDrop = 0;
	SAssignNew(Box, SDragAndDropVerticalBox)
		.OnCanAcceptDropAdvanced_Lambda([](const FDragDropEvent&, SDragAndDropVerticalBox::EItemDropZone Zone, int32, SVerticalBox::FSlot*)
		{
			return TOptional<SDragAndDropVerticalBox::EItemDropZone>(Zone);
		})
		.OnAcceptDrop_Lambda([&Box, &NumAcceptDrop, SecondChild](const FDragDropEvent&, SDragAndDropVerticalBox::EItemDropZone, int32, SVerticalBox::FSlot*)
		{
			// The handler is allowed to modify the children: it removes the slot that is being dragged.
			++NumAcceptDrop;
			Box->RemoveSlot(SecondChild);
			return FReply::Handled();
		});
	Box->AddSlot().AutoHeight()[FirstChild];
	Box->AddSlot().AutoHeight()[SecondChild];

	Box->SlatePrepass(1.f);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(100.f, 100.f), FSlateLayoutTransform());

	TSharedRef<FDragAndDropVerticalBoxOp> DragOp = MakeShared<FDragAndDropVerticalBoxOp>();
	DragOp->SlotIndexBeingDragged = 1;
	DragOp->SlotBeingDragged = nullptr;

	const FVector2f DropPosition(50.f, 10.f); // Over the first child.
	const FPointerEvent PointerEvent(0, DropPosition, DropPosition, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
	const FDragDropEvent DragDropEvent(PointerEvent, DragOp);

	Box->OnDragOver(Geometry, DragDropEvent);

	// Without the fix, Children.Move(1, 0) is called on a box that now has a single child.
	const FReply Reply = Box->OnDrop(Geometry, DragDropEvent);

	TestEqual(TEXT("OnAcceptDrop was called"), NumAcceptDrop, 1);
	TestTrue(TEXT("The drop is handled"), Reply.IsEventHandled());
	if (TestEqual(TEXT("The box has one child left"), Box->GetChildren()->Num(), 1))
	{
		TestTrue(TEXT("The remaining child is the first child"), &Box->GetChildren()->GetChildAt(0).Get() == static_cast<SWidget*>(&FirstChild.Get()));
	}
	return true;
}

// SWidget::FindChildGeometry used FindChecked and hard-crashed for a widget that is not a visible descendant.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreWidgetFindChildGeometryTest, "Slate.Core.Widget.FindChildGeometryCollapsedChild", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreWidgetFindChildGeometryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<STestLeafWidget> VisibleChild = SNew(STestLeafWidget).DesiredSize(FVector2D(100.f, 50.f));
	TSharedRef<STestLeafWidget> CollapsedChild = SNew(STestLeafWidget).DesiredSize(FVector2D(100.f, 50.f)).Visibility(EVisibility::Collapsed);

	TSharedRef<STestVerticalBox> Box = SNew(STestVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[VisibleChild]
		+ SVerticalBox::Slot().AutoHeight()[CollapsedChild];
	Box->SlatePrepass(1.f);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(100.f, 100.f), FSlateLayoutTransform());

	const FGeometry VisibleGeometry = Box->FindChildGeometry(Geometry, VisibleChild);
	TestEqual(TEXT("The visible child has its desired height"), VisibleGeometry.GetLocalSize().Y, 50.f);

	// The fix reports an ensure and returns an empty geometry instead of the FindChecked fatal error.
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("is not a visible descendant"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);

	const FGeometry CollapsedGeometry = Box->FindChildGeometry(Geometry, CollapsedChild);
	TestTrue(TEXT("A collapsed child gets an empty geometry"), FVector2f(CollapsedGeometry.GetLocalSize()) == FVector2f::ZeroVector);
	return true;
}

// SWidgetConstruct ignored the PixelSnappingMethod declarative argument.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreWidgetPixelSnappingArgumentTest, "Slate.Core.Widget.PixelSnappingMethodArgument", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreWidgetPixelSnappingArgumentTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	TSharedRef<STestLeafWidget> DefaultWidget = SNew(STestLeafWidget);
	TestTrue(TEXT("The default pixel snapping is Inherit"), DefaultWidget->GetPixelSnapping() == EWidgetPixelSnapping::Inherit);

	TSharedRef<STestLeafWidget> DisabledWidget = SNew(STestLeafWidget).PixelSnappingMethod(EWidgetPixelSnapping::Disabled);
	TestTrue(TEXT("The PixelSnappingMethod argument is applied"), DisabledWidget->GetPixelSnapping() == EWidgetPixelSnapping::Disabled);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
