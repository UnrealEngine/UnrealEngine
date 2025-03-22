// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolItemList.h"
#include "Tools/NavigationTool/Items/NavigationToolItem.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolItemChip.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolItemList"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolItemList::Construct(const FArguments& InArgs
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	InView->GetOnToolViewRefreshed().AddSP(this, &SNavigationToolItemList::Refresh);
	InItem->OnExpansionChanged().AddSP(this, &SNavigationToolItemList::OnItemExpansionChanged);

	ChildSlot
		.HAlign(HAlign_Left)
		[
			SAssignNew(ItemListBox, SScrollBox)
			.ConsumeMouseWheel(EConsumeMouseWheel::Always)
			.Orientation(Orient_Horizontal)
			.ScrollBarThickness(FVector2D(2.f))
		];

	Refresh();
}

SNavigationToolItemList::~SNavigationToolItemList()
{
	if (WeakView.IsValid())
	{
		WeakView.Pin()->GetOnToolViewRefreshed().RemoveAll(this);
	}
	if (WeakItem.IsValid())
	{
		WeakItem.Pin()->OnExpansionChanged().RemoveAll(this);
	}
}

void SNavigationToolItemList::OnItemExpansionChanged(const TSharedPtr<INavigationToolView>& InToolView, bool bInIsExpanded)
{
	Refresh();
}

void SNavigationToolItemList::Refresh()
{
	ItemListBox->ClearChildren();
	WeakChildItems.Reset();

	const FNavigationToolItemPtr ParentItem = WeakItem.Pin();
	const TSharedPtr<SNavigationToolTreeRow> TreeRow = WeakRowWidget.Pin();
	const TSharedPtr<FNavigationToolView> ToolView = StaticCastSharedPtr<FNavigationToolView>(WeakView.Pin());

	if (!ParentItem.IsValid() || !ToolView.IsValid() || !TreeRow.IsValid())
	{
		return;
	}

	TSet<FNavigationToolItemPtr> DisallowedItems;
	{
		TArray<FNavigationToolItemPtr> ItemsToDisallow;

		// First get the Children in the Navigation Tool View to see if we need to Disallow some of the Items
		// to avoid redundancy or unnecessarily showing other item's children (e.g. an actor's)
		static const TSet<FNavigationToolItemPtr> EmptySet;
		ToolView->GetChildrenOfItem(ParentItem, ItemsToDisallow, ENavigationToolItemViewMode::ItemTree, EmptySet);

		// If Parent item is Collapsed, only disallow items that are top levels (as these should deal with their own item list)
		// Items that can't be top level should be visualized by the Parent Item when Collapsed
		if (!EnumHasAllFlags(ToolView->GetViewItemFlags(ParentItem), ENavigationToolItemFlags::Expanded))
		{
			// keep only top level items
			ItemsToDisallow.RemoveAllSwap([](const FNavigationToolItemPtr& Child)
				{
					return !Child.IsValid() || !Child->CanBeTopLevel();
				}
				, EAllowShrinking::No);
		}

		DisallowedItems.Append(MoveTemp(ItemsToDisallow));
	}

	TArray<FNavigationToolItemPtr> Children;
	ToolView->GetChildrenOfItem(ParentItem, Children, ENavigationToolItemViewMode::HorizontalItemList, DisallowedItems);

	// TArray<>::Pop will be removing the item from the end which results in the Item List being in reverse
	// so instead of immediately adding it to the slot , we will add it to this array and reverse it
	TArray<FNavigationToolItemPtr> ItemsToAdd;

	const INavigationToolView& ToolViewConstRef = *ToolView;

	while (!Children.IsEmpty())
	{
		const FNavigationToolItemPtr Child = Children.Pop();

		if (!Child.IsValid() || DisallowedItems.Contains(Child))
		{
			continue;
		}

		if (Child->IsViewModeSupported(ENavigationToolItemViewMode::HorizontalItemList, ToolViewConstRef))
		{
			ItemsToAdd.Add(Child);
		}
		else
		{
			ToolView->GetChildrenOfItem(Child, Children, ENavigationToolItemViewMode::HorizontalItemList, DisallowedItems);
		}
	}

	WeakChildItems.Reserve(ItemsToAdd.Num());

	for (int32 ItemIndex = ItemsToAdd.Num() - 1; ItemIndex >= 0; --ItemIndex)
	{
		const FNavigationToolItemPtr& Item = ItemsToAdd[ItemIndex];
		WeakChildItems.Add(Item);
		ItemListBox->AddSlot()
			.Padding(0.f, 1.f)
			[
				SNew(SNavigationToolItemChip, Item.ToSharedRef(), ToolView)
				.OnItemChipClicked(this, &SNavigationToolItemList::OnItemChipSelected)
				.ChipStyle(TreeRow->GetStyle())
				.OnValidDragOver(this, &SNavigationToolItemList::OnItemChipValidDragOver)
			];
	}
}

FReply SNavigationToolItemList::OnItemChipSelected(const FNavigationToolItemPtr& InItem, const FPointerEvent& InMouseEvent)
{
	const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin();
	const FNavigationToolItemPtr ParentItem = WeakItem.Pin();

	if (!InItem.IsValid() || !ToolView.IsValid() || !ParentItem.IsValid())
	{
		return FReply::Unhandled();
	}

	TArray<FNavigationToolItemPtr> SelectedItems = ToolView->GetSelectedItems();

	ENavigationToolItemSelectionFlags SelectionFlags = ENavigationToolItemSelectionFlags::SignalSelectionChange;

	if (InMouseEvent.IsControlDown())
	{
		// Deselect if the Item in question is already selected (i.e. CTRL also behaves like a Toggle)
		if (ToolView->IsItemSelected(InItem))
		{
			SelectedItems.Remove(InItem);
			ToolView->SelectItems(MoveTemp(SelectedItems), SelectionFlags);
			return FReply::Handled();
		}

		SelectionFlags |= ENavigationToolItemSelectionFlags::AppendToCurrentSelection;
	}

	// add the given item since it will be selected regardless if Shift (Range Selection) is pressed or not
	TArray<FNavigationToolItemPtr> ItemsToSelect { InItem };

	if (InMouseEvent.IsShiftDown() && !SelectedItems.IsEmpty())
	{
		// Similar to Control, Shift should always append Selections, never remove
		SelectionFlags |= ENavigationToolItemSelectionFlags::AppendToCurrentSelection;

		int32 StartIndex = INDEX_NONE;

		// Find whether there's a Child in the Selected Item List.
		// Iterate in Reverse order since we want more recent Selections to take precedence
		for (int32 ItemIndex = SelectedItems.Num() - 1; ItemIndex >= 0; --ItemIndex)
		{
			StartIndex = WeakChildItems.Find(SelectedItems[ItemIndex]);
			if (StartIndex != INDEX_NONE)
			{
				break;
			}
		}

		// If we manage to find an already selected child, start the range selection
		if (StartIndex != INDEX_NONE)
		{
			int32 TargetIndex = WeakChildItems.Find(InItem);

			StartIndex  = FMath::Clamp(StartIndex, 0, WeakChildItems.Num());
			TargetIndex = FMath::Clamp(TargetIndex, 0, WeakChildItems.Num());

			// If Target Index comes before, just iterate normally, and reverse later
			if (TargetIndex < StartIndex)
			{
				Swap(StartIndex, TargetIndex);
			}

			// Empty List as we're going to add the InItem anyway through the List Iteration
			ItemsToSelect.Empty(TargetIndex - StartIndex);

			for (int32 ItemIndex = StartIndex; ItemIndex <= TargetIndex; ++ItemIndex)
			{
				ItemsToSelect.Add(WeakChildItems[ItemIndex].Pin());
			}

			if (TargetIndex < StartIndex)
			{
				Algo::Reverse(ItemsToSelect);
			}
		}
	}

	ToolView->SelectItems(MoveTemp(ItemsToSelect), SelectionFlags);
	return FReply::Handled();
}

FReply SNavigationToolItemList::OnItemChipValidDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent)
{
	TSharedPtr<SNavigationToolTreeRow> TreeRow = WeakRowWidget.Pin();
	if (!TreeRow.IsValid())
	{
		return FReply::Unhandled();
	}

	// When Item Chip has a Valid Drag Over (i.e. a Supported Drag/Drop), make sure the Tree Row Holding this Item Chips simulates a Drag Leave
	// Slate App won't do it as it will still find the Widget under the mouse
	TreeRow->OnDragLeave(InDragDropEvent);

	return FReply::Handled();
}

}

#undef LOCTEXT_NAMESPACE
