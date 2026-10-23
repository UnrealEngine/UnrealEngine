// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

DECLARE_DELEGATE_OneParam(FOnNiagaraDiffSelectionChanged, TConstArrayView<const FNiagaraDiffEntry*> /*RootFirstChain*/);

/** Tree of a diff's entries with old and new value columns, shared by the system and script diff windows. */
class SNiagaraDiffTree : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraDiffTree) {}
		/** Called with the selected entry and its ancestors below the root entry, outermost first; empty when nothing is selected. */
		SLATE_EVENT(FOnNiagaraDiffSelectionChanged, OnSelectionChanged)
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

	FOnNiagaraDiffSelectionChanged OnSelectionChanged;
	TSharedPtr<FNiagaraDiffEntry> Root;
	TArray<FEntryRef> RootItems;
	TMap<const FNiagaraDiffEntry*, TSharedPtr<FNiagaraDiffEntry>> ParentByEntry;
	TSharedPtr<STreeView<FEntryRef>> TreeView;
	int32 NumCosmeticDifferences = 0;
	int32 NumDifferences = 0;
	bool bShowCosmetic = false;
};
