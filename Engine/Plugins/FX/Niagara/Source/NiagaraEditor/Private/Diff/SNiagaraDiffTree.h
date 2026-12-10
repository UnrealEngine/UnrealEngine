// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

DECLARE_DELEGATE_OneParam(FOnNiagaraDiffSelectionChanged, TConstArrayView<const FNiagaraDiffEntry*> /*RootFirstChain*/);
DECLARE_DELEGATE_RetVal_TwoParams(bool, FCanTakeNiagaraDiffEntry, TConstArrayView<const FNiagaraDiffEntry*> /*RootFirstChain*/, FText& /*OutReason*/);
DECLARE_DELEGATE_OneParam(FOnTakeNiagaraDiffEntry, TConstArrayView<const FNiagaraDiffEntry*> /*RootFirstChain*/);

/** Tree of a diff's entries with old and new value columns, shared by the system and script diff windows. */
class SNiagaraDiffTree : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraDiffTree)
		: _TakeIntoNew(true)
	{}
		/** Called with the selected entry and its ancestors below the root entry, outermost first; empty when nothing is selected. */
		SLATE_EVENT(FOnNiagaraDiffSelectionChanged, OnSelectionChanged)
		/** Opened on the right-clicked row, which is selected first. */
		SLATE_EVENT(FOnContextMenuOpening, OnContextMenuOpening)
		/** When bound, each row gets an arrow between the value columns that takes it, disabled with the reason when it can't be taken. */
		SLATE_EVENT(FCanTakeNiagaraDiffEntry, CanTake)
		SLATE_EVENT(FOnTakeNiagaraDiffEntry, OnTake)
		/** Which value column the take arrows point into. */
		SLATE_ARGUMENT(bool, TakeIntoNew)
		SLATE_ARGUMENT(FText, TakeToolTip)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Replaces the shown diff, expanding everything. */
	void SetRoot(const TSharedRef<FNiagaraDiffEntry>& InRoot);

	bool IsShowingCosmetic() const { return bShowCosmetic; }

	/** Previous and next difference, and expand or collapse all, for the window's toolbar. */
	TSharedRef<SWidget> MakeNavigationButtons();
	TSharedRef<SWidget> MakeShowCosmeticToggle();
	FText GetSummaryText() const;

private:
	using FEntryRef = TSharedRef<FNiagaraDiffEntry>;

	TSharedRef<ITableRow> GenerateRow(FEntryRef Entry, const TSharedRef<STableViewBase>& OwnerTable);
	void OnTreeSelectionChanged(TSharedPtr<FNiagaraDiffEntry> SelectedEntry, ESelectInfo::Type SelectInfo);
	void GetEntryChildren(FEntryRef Entry, TArray<FEntryRef>& OutChildren) const;
	bool IsEntryVisible(const FNiagaraDiffEntry& Entry) const;
	void RefreshTree();
	FReply SetAllExpansion(bool bExpanded);
	void SetExpansionRecursive(const FEntryRef& Entry, bool bExpanded);
	void GatherVisibleEntries(const FEntryRef& Entry, TArray<FEntryRef>& OutEntries) const;
	FReply SelectAdjacentDifference(int32 Direction);
	void BuildParentMap(const FEntryRef& Entry);
	/** The entry and its ancestors below the root entry, outermost first. */
	TArray<const FNiagaraDiffEntry*> GetChain(const FNiagaraDiffEntry* Entry) const;

	FOnNiagaraDiffSelectionChanged OnSelectionChanged;
	FCanTakeNiagaraDiffEntry CanTake;
	FOnTakeNiagaraDiffEntry OnTake;
	FText TakeToolTip;
	bool bTakeIntoNew = true;
	TSharedPtr<FNiagaraDiffEntry> Root;
	TArray<FEntryRef> RootItems;
	TMap<const FNiagaraDiffEntry*, TSharedPtr<FNiagaraDiffEntry>> ParentByEntry;
	TSharedPtr<STreeView<FEntryRef>> TreeView;
	int32 NumCosmeticDifferences = 0;
	int32 NumDifferences = 0;
	bool bShowCosmetic = false;
};
