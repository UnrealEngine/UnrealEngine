// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateWidgetTestHelpers.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

// Tests for the widgets of Widgets/Views: each one drives a list, table or header row into an edge case (stale selection, hidden column,
// invalid arguments, ...) that used to crash or misbehave, and checks that it now behaves sensibly.

namespace UE::Slate::Test::ViewWidgets
{
	TSharedRef<ITableRow> GenerateIntRow(TSharedPtr<int32> Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(STableRow<TSharedPtr<int32>>, OwnerTable)[SNew(STextBlock).Text(FText::AsNumber(Item.IsValid() ? *Item : -1))];
	}
}

/** SHeaderRow::InsertColumn(..., 0) with a filler column used to insert at INDEX_NONE. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateViewsHeaderRowInsertAtZeroTest, "Slate.Views.HeaderRow.InsertColumnAtZeroWithFillerColumn", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateViewsHeaderRowInsertAtZeroTest::RunTest(const FString& Parameters)
{
	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		+ SHeaderRow::Column(NAME_None).DefaultLabel(FText::GetEmpty()).FillWidth(1.0f);

	HeaderRow->InsertColumn(SHeaderRow::Column(TEXT("First")).DefaultLabel(FText::FromString(TEXT("First"))).FillWidth(1.0f), 0);

	const TIndirectArray<SHeaderRow::FColumn>& Columns = HeaderRow->GetColumns();
	if (TestEqual(TEXT("Two columns"), Columns.Num(), 2))
	{
		TestEqual(TEXT("New column inserted before the filler column"), Columns[0].ColumnId, FName(TEXT("First")));
		TestEqual(TEXT("Filler column stays last"), Columns[1].ColumnId, FName(NAME_None));
	}
	return true;
}

/** SHeaderRow::GetRowSizeForSlotIndex indexed Columns with a splitter slot index, which is off when an earlier column is hidden. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateViewsHeaderRowRowSizeHiddenColumnTest, "Slate.Views.HeaderRow.RowSizeForSlotSkipsHiddenColumns", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateViewsHeaderRowRowSizeHiddenColumnTest::RunTest(const FString& Parameters)
{
	TArray<FName> QueriedColumns;
	TArray<FName> HiddenColumns;
	HiddenColumns.Add(TEXT("A"));

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		.HiddenColumnsList(HiddenColumns)
		.OnGetMaxRowSizeForColumn_Lambda([&QueriedColumns](const FName& ColumnId, EOrientation)
		{
			QueriedColumns.Add(ColumnId);
			return FVector2D(1000.0, 10.0);
		})
		+ SHeaderRow::Column(TEXT("A")).DefaultLabel(FText::FromString(TEXT("A"))).FillWidth(1.0f)
		+ SHeaderRow::Column(TEXT("B")).DefaultLabel(FText::FromString(TEXT("B"))).FillWidth(1.0f)
		+ SHeaderRow::Column(TEXT("C")).DefaultLabel(FText::FromString(TEXT("C"))).FillWidth(1.0f);

	HeaderRow->GetRowSizeForSlotIndex(0);
	if (TestEqual(TEXT("Delegate queried once"), QueriedColumns.Num(), 1))
	{
		TestEqual(TEXT("Splitter slot 0 is the first visible column (B)"), QueriedColumns[0], FName(TEXT("B")));
	}
	QueriedColumns.Reset();
	HeaderRow->GetRowSizeForSlotIndex(2);
	TestEqual(TEXT("Slot 2 does not exist (only two generated headers)"), QueriedColumns.Num(), 0);
	return true;
}

/** SListView PageDown indexed ItemsSource[-1] when the selector item was no longer in the source and there were no live widgets. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateViewsListViewPageDownStaleSelectorTest, "Slate.Views.ListView.PageDownWithStaleSelectorItem", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateViewsListViewPageDownStaleSelectorTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::WidgetHelpers;
	using namespace UE::Slate::Test::ViewWidgets;
	TArray<TSharedPtr<int32>> Items;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Items.Add(MakeShared<int32>(Index));
	}

	TSharedRef<SListView<TSharedPtr<int32>>> ListView = SNew(SListView<TSharedPtr<int32>>)
		.ListItemsSource(&Items)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow_Static(&GenerateIntRow);

	TSharedPtr<int32> Removed = Items[2];
	ListView->SetSelection(Removed);
	Items.RemoveAt(2);

	// The list was never ticked, so it has no live widgets: a page is 0 items.
	ListView->OnKeyDown(FGeometry::MakeRoot(FVector2f(100.0f, 100.0f), FSlateLayoutTransform()), MakeKeyEvent(EKeys::PageDown));
	TArray<TSharedPtr<int32>> Selected = ListView->GetSelectedItems();
	if (TestEqual(TEXT("One item selected"), Selected.Num(), 1))
	{
		TestTrue(TEXT("The selected item is in the items source"), Items.Contains(Selected[0]));
	}
	return true;
}

/** STableViewBase input handlers dereferenced ScrollBar/ItemsPanel, which stay null when SListView::Construct rejects its arguments. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateViewsTableViewInvalidArgumentsInputTest, "Slate.Views.TableView.InputOnListViewWithInvalidArguments", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateViewsTableViewInvalidArgumentsInputTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::WidgetHelpers;
	// No ListItemsSource and no OnGenerateRow: the list only shows an error message.
	TSharedRef<SListView<TSharedPtr<int32>>> ListView = SNew(SListView<TSharedPtr<int32>>);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(100.0f, 100.0f), FSlateLayoutTransform());

	ListView->SetClipping(EWidgetClipping::ClipToBounds);
	ListView->OnMouseButtonDown(Geometry, MakeMouseEvent(EKeys::RightMouseButton));
	ListView->OnMouseButtonUp(Geometry, MakeMouseEvent(EKeys::RightMouseButton));
	TestFalse(TEXT("Not user scrolling"), ListView->IsUserScrolling());
	TestFalse(TEXT("Not right-click scrolling"), ListView->IsRightClickScrolling());
	return true;
}

/** STableViewBase::SetScrollbarPadding read an indeterminate scroll bar slot pointer when an external scroll bar was used. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateViewsTableViewExternalScrollbarPaddingTest, "Slate.Views.TableView.ScrollbarPaddingWithExternalScrollbar", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateViewsTableViewExternalScrollbarPaddingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::ViewWidgets;
	TArray<TSharedPtr<int32>> Items;
	Items.Add(MakeShared<int32>(1));
	TSharedRef<SListView<TSharedPtr<int32>>> ListView = SNew(SListView<TSharedPtr<int32>>)
		.ListItemsSource(&Items)
		.OnGenerateRow_Static(&GenerateIntRow)
		.ExternalScrollbar(SNew(SScrollBar));
	ListView->SetScrollbarPadding(FMargin(2.0f));
	TestTrue(TEXT("Padding set without an owned scroll bar slot"), true);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
