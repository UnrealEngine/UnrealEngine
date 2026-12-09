// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraSimCacheTreeView.h"

#include "ViewModels/NiagaraSimCacheViewModel.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"

#define LOCTEXT_NAMESPACE "NiagaraSimCacheTreeView"

class SNiagaraSimCacheTreeItem : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSimCacheTreeItem) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraSimCacheTreeItem>, Item)
		SLATE_ARGUMENT(TWeakPtr<SNiagaraSimCacheTreeView>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Item = InArgs._Item;
		Owner = InArgs._Owner;
	
		RefreshContent();
	}

	void RefreshContent() 
	{
		ChildSlot
		.Padding(2.0f)
		[
			Item->GetRowWidget()
		];
	}

	TSharedPtr<FNiagaraSimCacheTreeItem> Item;
	TWeakPtr<SNiagaraSimCacheTreeView> Owner;
};

//// Visibility Widget //////

void SSimCacheTreeViewVisibilityWidget::Construct(const FArguments& InArgs, TWeakPtr<FNiagaraSimCacheTreeItem> InTreeItem, TWeakPtr<SNiagaraSimCacheTreeView> InWeakTreeView)
{
	WeakTreeItem = InTreeItem;
	WeakTreeView = InWeakTreeView;

	ChildSlot
	.HAlign(HAlign_Center)
	.Padding(1.0f)
	[
		SNew(SCheckBox)
		.OnCheckStateChanged(this, &SSimCacheTreeViewVisibilityWidget::OnCheckStateChanged)
		.IsChecked(this, &SSimCacheTreeViewVisibilityWidget::GetCheckedState)
	];
	
}
	
void SSimCacheTreeViewVisibilityWidget::OnCheckStateChanged(ECheckBoxState NewState)
{
	TSharedPtr<SNiagaraSimCacheTreeView> TreeView = WeakTreeView.Pin();
	TSharedPtr<FNiagaraSimCacheTreeItem> TreeItem = WeakTreeItem.Pin();
	
	if(TreeView.IsValid() && TreeItem.IsValid())
	{
		TreeView->VisibilityButtonClicked(TreeItem.ToSharedRef());
	}
}

ECheckBoxState SSimCacheTreeViewVisibilityWidget::GetCheckedState() const
{
	TSharedPtr<SNiagaraSimCacheTreeView> TreeView = WeakTreeView.Pin();
	TSharedPtr<FNiagaraSimCacheTreeItem> TreeItem = WeakTreeItem.Pin();

	if (TreeView.IsValid() && TreeItem.IsValid())
	{
		return TreeView->GetFilterCheckedState(TreeItem);
	}

	return ECheckBoxState::Unchecked;
}

///// Tree View Widget


void SNiagaraSimCacheTreeView::SetupRootEntries()
{
	// Show the selected buffer's attributes directly; its own (parent) row is redundant once the buffer is selected.
	ActiveRootEntries.Reset();
	if (const TArray<TSharedRef<FNiagaraSimCacheTreeItem>>* SelectedRoots = ViewModel->GetSelectedRootEntries())
	{
		for (const TSharedRef<FNiagaraSimCacheTreeItem>& Root : *SelectedRoots)
		{
			ActiveRootEntries.Append(Root->Children);
		}
	}
}

void SNiagaraSimCacheTreeView::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._SimCacheViewModel;

	ViewModel->OnBufferChanged().AddSP(this, &SNiagaraSimCacheTreeView::OnBufferChanged);
	ViewModel->OnSimCacheChanged().AddSP(this, &SNiagaraSimCacheTreeView::OnSimCacheChanged);

	ViewModel->BuildEntries(SharedThis(this));
	
	TreeView = SNew(STreeView<TSharedRef<FNiagaraSimCacheTreeItem>>)
	.SelectionMode(ESelectionMode::Single)
	.TreeItemsSource(&ActiveRootEntries)
	.OnGenerateRow(this, &SNiagaraSimCacheTreeView::OnGenerateRow)
	.OnGeneratePinnedRow(this, &SNiagaraSimCacheTreeView::OnGenerateRow)
	.ShouldStackHierarchyHeaders(true)
	.OnGetChildren(this, &SNiagaraSimCacheTreeView::OnGetChildren);

	SetupRootEntries();

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search attributes"))
				.OnTextChanged(this, &SNiagaraSimCacheTreeView::OnSearchTextChanged)
				.OnTextCommitted(this, &SNiagaraSimCacheTreeView::OnSearchTextCommitted)
				.OnSearch(SSearchBox::FOnSearch::CreateSP(this, &SNiagaraSimCacheTreeView::OnSearchButtonClicked))
				.SearchResultData(this, &SNiagaraSimCacheTreeView::GetSearchResultData)
				.DelayChangeNotificationsWhileTyping(true)
			]
			// Padding aligns this with the column of per-row visibility checkboxes.
			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 2.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("ToggleAllAttributes", "Show or hide all attributes"))
				.IsChecked(this, &SNiagaraSimCacheTreeView::GetSelectAllCheckedState)
				.OnCheckStateChanged(this, &SNiagaraSimCacheTreeView::OnSelectAllCheckStateChanged)
				.Visibility_Lambda([this]() -> EVisibility
				{
					return ShouldShowComponentView() ? EVisibility::Visible : EVisibility::Collapsed;
				})
			]
		]
		+SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			TreeView.ToSharedRef()
		]
	];
}


TSharedRef<ITableRow> SNiagaraSimCacheTreeView::OnGenerateRow(TSharedRef<FNiagaraSimCacheTreeItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	// No-hover variants (defined in FNiagaraEditorStyle) so mouse-over doesn't highlight rows; selection highlight is kept.
	static const char* ItemStyles[] =
	{
		"NiagaraEditor.SimCache.SystemItem.NoHover",
		"NiagaraEditor.SimCache.EmitterItem.NoHover",
		"NiagaraEditor.SimCache.ComponentItem.NoHover",
		"NiagaraEditor.SimCache.DataInterfaceItem.NoHover",
		"NiagaraEditor.SimCache.DebugData.NoHover"
	};
	static_assert(UE_ARRAY_COUNT(ItemStyles) == int(ENiagaraSimCacheOverviewItemType::MAX), "Mismatch on style count");

	return SNew(STableRow<TSharedRef<FNiagaraSimCacheTreeItem>>, OwnerTable)
	.Style(FNiagaraEditorStyle::Get(), ItemStyles[static_cast<int32>(Item->GetType())])
	[
		SNew(SNiagaraSimCacheTreeItem)
		.Item(Item)
		.Owner(SharedThis(this))
	];
}

void SNiagaraSimCacheTreeView::OnGetChildren(TSharedRef<FNiagaraSimCacheTreeItem> InItem,
	TArray<TSharedRef<FNiagaraSimCacheTreeItem>>& OutChildren)
{
	OutChildren = InItem.Get().Children;
}

void SNiagaraSimCacheTreeView::OnBufferChanged()
{
	SetupRootEntries();

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SNiagaraSimCacheTreeView::OnSimCacheChanged()
{
	ViewModel->BuildEntries(SharedThis(this));
	SetupRootEntries();

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

ECheckBoxState SNiagaraSimCacheTreeView::GetFilterCheckedState(TSharedPtr<FNiagaraSimCacheTreeItem> InItem) const
{
	// Leaf node we get the state directly
	if (InItem->Children.Num() == 0)
	{
		return ViewModel->IsComponentFiltered(InItem->GetFilterName()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	// Recurse children to figure out the state
	TOptional<ECheckBoxState> IsChecked;
	for (const TSharedRef<FNiagaraSimCacheTreeItem>& ChildItem : InItem->Children)
	{
		const ECheckBoxState ChildCheckState = GetFilterCheckedState(ChildItem);
		if (!IsChecked.IsSet())
		{
			IsChecked = ChildCheckState;
		}
		else if (ChildCheckState != IsChecked.GetValue())
		{
			return ECheckBoxState::Undetermined;
		}
	}
	return IsChecked.Get(ECheckBoxState::Unchecked);
}

void SNiagaraSimCacheTreeView::VisibilityButtonClicked(TSharedRef<FNiagaraSimCacheTreeItem> InItem)
{
	// Leaf node, apply the toggle directly
	if (InItem->Children.Num() == 0)
	{
		ViewModel->ToggleComponentFiltered(InItem->GetFilterName());
		return;
	}

	// Toggle children
	for (const TSharedRef<FNiagaraSimCacheTreeItem>& ChildItem : InItem->Children)
	{
		VisibilityButtonClicked(ChildItem);
	}
}

bool SNiagaraSimCacheTreeView::IsItemSelected(TSharedRef<FNiagaraSimCacheTreeItem> InItem)
{
	return TreeView->GetSelectedItems().Contains(InItem);
}

void SNiagaraSimCacheTreeView::ClearFilterSelection()
{
	ViewModel->SetAllComponentFiltered(false);
}

void SNiagaraSimCacheTreeView::SelectAll()
{
	if(!ViewModel->IsCacheValid())
	{
		return;
	}

	ViewModel->SetAllComponentFiltered(true);
}

FReply SNiagaraSimCacheTreeView::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Gate on tree focus: otherwise Enter from the sibling search box bubbles here and toggles a checkbox instead of cycling results.
	if (InKeyEvent.GetKey() == EKeys::Enter && TreeView.IsValid() && TreeView->HasAnyUserFocusOrFocusedDescendants())
	{
		const TArray<TSharedRef<FNiagaraSimCacheTreeItem>> SelectedItems = TreeView->GetSelectedItems();
		if (SelectedItems.Num() > 0)
		{
			VisibilityButtonClicked(SelectedItems[0]);
			return FReply::Handled();
		}
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

ECheckBoxState SNiagaraSimCacheTreeView::GetSelectAllCheckedState() const
{
	TOptional<ECheckBoxState> CombinedState;
	if (const TArray<TSharedRef<FNiagaraSimCacheTreeItem>>* RootEntries = ViewModel->GetSelectedRootEntries())
	{
		for (const TSharedRef<FNiagaraSimCacheTreeItem>& Root : *RootEntries)
		{
			const ECheckBoxState RootState = GetFilterCheckedState(Root);
			if (!CombinedState.IsSet())
			{
				CombinedState = RootState;
			}
			else if (CombinedState.GetValue() != RootState)
			{
				return ECheckBoxState::Undetermined;
			}
		}
	}

	return CombinedState.Get(ECheckBoxState::Unchecked);
}

void SNiagaraSimCacheTreeView::OnSelectAllCheckStateChanged(ECheckBoxState NewState)
{
	if (NewState == ECheckBoxState::Checked)
	{
		SelectAll();
	}
	else
	{
		ClearFilterSelection();
	}
}

void SNiagaraSimCacheTreeView::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText;
	RefreshSearchResults();
}

void SNiagaraSimCacheTreeView::OnSearchTextCommitted(const FText& InText, ETextCommit::Type CommitType)
{
	if (CommitType == ETextCommit::OnEnter && SearchResults.Num() > 0)
	{
		const bool bShiftDown = FSlateApplication::Get().GetModifierKeys().IsShiftDown();
		FocusSearchResult(FocusedSearchResultIndex + (bShiftDown ? -1 : 1));
	}
}

void SNiagaraSimCacheTreeView::OnSearchButtonClicked(SSearchBox::SearchDirection Direction)
{
	if (SearchResults.Num() == 0)
	{
		return;
	}

	FocusSearchResult(FocusedSearchResultIndex + (Direction == SSearchBox::Next ? 1 : -1));
}

TOptional<SSearchBox::FSearchResultData> SNiagaraSimCacheTreeView::GetSearchResultData() const
{
	if (SearchResults.Num() == 0)
	{
		return TOptional<SSearchBox::FSearchResultData>();
	}

	SSearchBox::FSearchResultData ResultData;
	ResultData.NumSearchResults = SearchResults.Num();
	ResultData.CurrentSearchResultIndex = FocusedSearchResultIndex == INDEX_NONE ? INDEX_NONE : FocusedSearchResultIndex + 1;
	return ResultData;
}

void SNiagaraSimCacheTreeView::RefreshSearchResults()
{
	SearchResults.Reset();
	FocusedSearchResultIndex = INDEX_NONE;

	const FString SearchString = SearchText.ToString();
	if (!SearchString.IsEmpty())
	{
		TArray<TSharedRef<FNiagaraSimCacheTreeItem>> AncestorChain;
		for (const TSharedRef<FNiagaraSimCacheTreeItem>& Root : ActiveRootEntries)
		{
			GatherSearchMatches(Root, SearchString, AncestorChain);
		}
	}

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}

	if (SearchResults.Num() > 0)
	{
		FocusSearchResult(0);
	}
}

void SNiagaraSimCacheTreeView::GatherSearchMatches(const TSharedRef<FNiagaraSimCacheTreeItem>& Item, const FString& SearchString, TArray<TSharedRef<FNiagaraSimCacheTreeItem>>& AncestorChain)
{
	AncestorChain.Add(Item);

	if (Item->GetDisplayNameText().ToString().Contains(SearchString))
	{
		SearchResults.Add(Item);

		// Expand ancestors so the matched row is reachable.
		for (const TSharedRef<FNiagaraSimCacheTreeItem>& Ancestor : AncestorChain)
		{
			TreeView->SetItemExpansion(Ancestor, true);
		}
	}

	for (const TSharedRef<FNiagaraSimCacheTreeItem>& Child : Item->Children)
	{
		GatherSearchMatches(Child, SearchString, AncestorChain);
	}

	AncestorChain.Pop();
}

void SNiagaraSimCacheTreeView::FocusSearchResult(int32 Index)
{
	if (SearchResults.Num() == 0)
	{
		FocusedSearchResultIndex = INDEX_NONE;
		return;
	}

	const int32 Count = SearchResults.Num();
	FocusedSearchResultIndex = ((Index % Count) + Count) % Count;

	// Use RequestScrollIntoView, NOT RequestNavigateToItem: the latter moves keyboard focus into the tree, which interrupts typing and stops Enter in the search box from cycling.
	const TSharedRef<FNiagaraSimCacheTreeItem>& FocusedItem = SearchResults[FocusedSearchResultIndex];
	TreeView->ClearSelection();
	TreeView->SetItemSelection(FocusedItem, true, ESelectInfo::Direct);
	TreeView->RequestScrollIntoView(FocusedItem);
}

bool SNiagaraSimCacheTreeView::ShouldShowComponentView() const
{
	if (ViewModel)
	{
		switch (ViewModel->GetSelectionMode())
		{
			case FNiagaraSimCacheViewModel::ESelectionMode::SystemInstance:
			case FNiagaraSimCacheViewModel::ESelectionMode::Emitter:
				return true;
		}
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
