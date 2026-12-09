// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsTableViewerModel.h"
#include "Widgets/Views/SListView.h"

namespace UE::Editor::DataStorage
{
	/**
	 * Base for the Slate list and tree views inside the TEDS table viewers, for behavior every TEDS viewer shares on top of the Slate view.
	 * BaseViewType is the Slate view, e.g. SListView<TableViewerItemPtr> or STreeView<TableViewerItemPtr>.
	 */
	template<typename BaseViewType>
	class TTedsTableViewBase : public BaseViewType
	{
	public:
		/**
		 * Overridden from SListView. Items OnIsSelectableOrNavigable rejects can't be selected by any path (click, Select All, programmatic)
		 */
		virtual void Private_SetItemSelection(TableViewerItemPtr TheItem, bool bShouldBeSelected, bool bWasUserDirected = false) override
		{
			if (bShouldBeSelected && !this->Private_IsItemSelectableOrNavigable(TheItem))
			{
				return;
			}
			BaseViewType::Private_SetItemSelection(TheItem, bShouldBeSelected, bWasUserDirected);
		}

		/** Overridden from SListView. Range selection adds items directly rather than through Private_SetItemSelection, so drop the unselectable ones. */
		virtual void Private_SelectRangeFromCurrentTo(TableViewerItemPtr InRangeSelectionEnd) override
		{
			BaseViewType::Private_SelectRangeFromCurrentTo(InRangeSelectionEnd);

			for (auto It = this->SelectedItems.CreateIterator(); It; ++It)
			{
				if (!this->Private_IsItemSelectableOrNavigable(*It))
				{
					It.RemoveCurrent();
				}
			}
		}

		/**
		 * Deselect selected items that can no longer be selected, e.g. after their row became unselectable. 
		 * Signals a single selection change if anything was deselected.
		 */
		void DeselectUnselectableItems()
		{
			TArray<TableViewerItemPtr> UnselectableItems;
			for (const TableViewerItemPtr& SelectedItem : this->SelectedItems)
			{
				if (!this->Private_IsItemSelectableOrNavigable(SelectedItem))
				{
					UnselectableItems.Add(SelectedItem);
				}
			}
			this->SetItemSelection(UnselectableItems, false);
		}
	};

	/** The flat list view of the TEDS table viewer */
	using STedsListView = TTedsTableViewBase<SListView<TableViewerItemPtr>>;
}
