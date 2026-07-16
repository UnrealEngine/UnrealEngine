// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

#include "Misc/FilterCollection.h"
#include "Misc/TextFilter.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class FModularTestViewModel;
struct FTestLogMessage;
class FTestItemBase;
class IDetailsView;

using FTestItemPtr = TSharedPtr<FTestItemBase>;

class SModularTestRunnerWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SModularTestRunnerWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SModularTestRunnerWindow() override;

private:
	TSharedRef<ITableRow> OnGenerateRow(FTestItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateRow(TSharedRef<FTestLogMessage> Message, const TSharedRef<STableViewBase>& OwnerTable) const;
	void OnGetChildren(FTestItemPtr Item, TArray<FTestItemPtr>& OutChildren);
	void OnSelectionChanged(FTestItemPtr Item, ESelectInfo::Type);
	void OnItemDoubleClicked(FTestItemPtr Item);
	void OnMountRequested(const TArray<FTestItemPtr>& Items) const;

	void OnCheckStateChanged(ECheckBoxState NewState, FTestItemPtr Item);
	void OnDataChanged();
	void ReselectRebuiltItem();
	FReply OnClickRunButton() const;
	void OnRunStateChanged() const;
	void OnFilterTextChanged(const FText& InText);
	void UpdateFilters();
	void OnFilterChanged();

	TSet<FName> GetExpansionKeys() const;
	void SetExpansionFromKeys(const TArray<TSharedPtr<FTestItemBase>>& Items, const TSet<FName>& Keys);
	FText OnGetCheckedTestsCount() const;
	FText OnGetLogMessageTitle() const;
	TSharedPtr<SWidget> OnContextMenuOpening() const;

	ECheckBoxState GetCheckState(FTestItemPtr Item) const;
	void SetCheckState(const FTestItemPtr& Item, bool bChecked, bool bIsCascade = false, bool bRespectFilters = true) const;
	void SetCheckStateForAllItems(bool bCheckAllItems);
	const FSlateBrush* GetRunAutomationIcon() const;
	TSharedRef<SWidget> BuildRunButton() const;
	TSharedRef<SWidget> BuildRefreshButton() const;
	void UpdateMessageLogs();
	bool DoesItemPassesFilters(const FTestItemPtr& Item) const;

	TSharedPtr<FModularTestViewModel> ViewModel;
	TSharedPtr<STreeView<FTestItemPtr>> TreeView;
	TSharedPtr<SListView<TSharedRef<FTestLogMessage>>> LogListView;
	FTestItemPtr SelectedItem;
	TArray<TSharedRef<FTestLogMessage>> MessageLogs;
	TSharedPtr<IDetailsView> DetailsView;

	TSharedPtr<TFilterCollection<FTestItemPtr> > FilterCollection;
	TSharedPtr<TTextFilter<FTestItemPtr>> TextFilter;
	TMap<FTestItemPtr, bool> FilteredItems;
	TArray<FTestItemPtr> FilteredRootItems;

	TSet<FName> ExpandedKeys;
	bool bHasLoadedExpandedKeys = false;
};

#endif // WITH_MODULAR_TEST_RUNNER
