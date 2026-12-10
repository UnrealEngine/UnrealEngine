// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/SNiagaraDiffTree.h"

#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SNiagaraDiffTree"

namespace SNiagaraDiffTreePrivate
{
	const FName ColumnChange("Change");
	const FName ColumnNew("New");
	const FName ColumnOld("Old");
	const FName ColumnTake("Take");

	FSlateColor GetKindColor(const FNiagaraDiffEntry& Entry)
	{
		if (Entry.bCosmetic)
		{
			return FSlateColor::UseSubduedForeground();
		}
		switch (Entry.Kind)
		{
			case ENiagaraDiffKind::Added:	return FLinearColor(0.35f, 0.8f, 0.35f);
			case ENiagaraDiffKind::Removed:	return FLinearColor(0.9f, 0.35f, 0.3f);
			case ENiagaraDiffKind::Changed:	return FLinearColor(0.95f, 0.75f, 0.3f);
			case ENiagaraDiffKind::Moved:	return FLinearColor(0.4f, 0.7f, 1.0f);
			default:						return FSlateColor::UseForeground();
		}
	}

	FText GetKindText(ENiagaraDiffKind Kind)
	{
		switch (Kind)
		{
			case ENiagaraDiffKind::Added:	return LOCTEXT("KindAdded", "Added");
			case ENiagaraDiffKind::Removed:	return LOCTEXT("KindRemoved", "Removed");
			case ENiagaraDiffKind::Changed:	return LOCTEXT("KindChanged", "Changed");
			case ENiagaraDiffKind::Moved:	return LOCTEXT("KindMoved", "Moved");
			default:						return FText();
		}
	}

	class SDiffEntryRow : public SMultiColumnTableRow<TSharedRef<FNiagaraDiffEntry>>
	{
	public:
		SLATE_BEGIN_ARGS(SDiffEntryRow)
			: _TakeIntoNew(true)
		{}
			SLATE_ARGUMENT(TArray<const FNiagaraDiffEntry*>, Chain)
			SLATE_EVENT(FCanTakeNiagaraDiffEntry, CanTake)
			SLATE_EVENT(FOnTakeNiagaraDiffEntry, OnTake)
			SLATE_ARGUMENT(bool, TakeIntoNew)
			SLATE_ARGUMENT(FText, TakeToolTip)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, const TSharedRef<FNiagaraDiffEntry>& InEntry)
		{
			Entry = InEntry;
			Chain = InArgs._Chain;
			OnTake = InArgs._OnTake;
			bTakeIntoNew = InArgs._TakeIntoNew;
			TakeToolTip = InArgs._TakeToolTip;
			bCanTake = InArgs._CanTake.IsBound() && InArgs._CanTake.Execute(Chain, CannotTakeReason);
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments(), OwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (ColumnName == ColumnTake)
			{
				// Groups with nothing takeable stay blank; a change that can't be taken shows why.
				if (!bCanTake && Entry->Kind == ENiagaraDiffKind::Container)
				{
					return SNullWidget::NullWidget;
				}
				return SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(2.0f, 0.0f))
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.IsEnabled(bCanTake)
					.ToolTipText(bCanTake ? TakeToolTip : CannotTakeReason)
					.OnClicked(this, &SDiffEntryRow::OnTakeClicked)
					[
						SNew(SImage).Image(FAppStyle::GetBrush(bTakeIntoNew ? "Icons.ArrowRight" : "Icons.ArrowLeft")).ColorAndOpacity(FSlateColor::UseForeground())
					];
			}

			if (ColumnName == ColumnChange)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SExpanderArrow, SharedThis(this))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(STextBlock).Text(GetKindText(Entry->Kind)).ColorAndOpacity(GetKindColor(*Entry))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(Entry->Label).ToolTipText(Entry->Label)
					];
			}

			const bool bIsOld = ColumnName == ColumnOld;
			const FText& Value = bIsOld ? Entry->OldValue : Entry->NewValue;
			return SNew(STextBlock).Text(Value).ToolTipText(Value).ColorAndOpacity(bIsOld ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
		}

	private:
		FReply OnTakeClicked()
		{
			OnTake.ExecuteIfBound(Chain);
			return FReply::Handled();
		}

		TSharedPtr<FNiagaraDiffEntry> Entry;
		TArray<const FNiagaraDiffEntry*> Chain;
		FOnTakeNiagaraDiffEntry OnTake;
		FText TakeToolTip;
		FText CannotTakeReason;
		bool bCanTake = false;
		bool bTakeIntoNew = true;
	};
}

void SNiagaraDiffTree::Construct(const FArguments& InArgs)
{
	using namespace SNiagaraDiffTreePrivate;

	OnSelectionChanged = InArgs._OnSelectionChanged;
	CanTake = InArgs._CanTake;
	OnTake = InArgs._OnTake;
	TakeToolTip = InArgs._TakeToolTip;
	bTakeIntoNew = InArgs._TakeIntoNew;

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow);
	HeaderRow->AddColumn(SHeaderRow::Column(ColumnChange).DefaultLabel(LOCTEXT("ChangeColumn", "Change")).FillWidth(0.5f));
	HeaderRow->AddColumn(SHeaderRow::Column(ColumnOld).DefaultLabel(LOCTEXT("OldColumn", "Old")).FillWidth(0.25f));
	if (CanTake.IsBound())
	{
		HeaderRow->AddColumn(SHeaderRow::Column(ColumnTake).DefaultLabel(FText()).DefaultTooltip(TakeToolTip).FixedWidth(24.0f).HAlignCell(HAlign_Center));
	}
	HeaderRow->AddColumn(SHeaderRow::Column(ColumnNew).DefaultLabel(LOCTEXT("NewColumn", "New")).FillWidth(0.25f));

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SAssignNew(TreeView, STreeView<FEntryRef>)
			.TreeItemsSource(&RootItems)
			.OnGenerateRow(this, &SNiagaraDiffTree::GenerateRow)
			.OnGetChildren(this, &SNiagaraDiffTree::GetEntryChildren)
			.OnSelectionChanged(this, &SNiagaraDiffTree::OnTreeSelectionChanged)
			.OnContextMenuOpening(InArgs._OnContextMenuOpening)
			.SelectionMode(ESelectionMode::Single)
			.HeaderRow(HeaderRow)
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return NumCosmeticDifferences > 0 ? LOCTEXT("OnlyCosmeticDifferences", "Only cosmetic differences, which are hidden") : LOCTEXT("NoDifferences", "No differences detected"); })
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Visibility_Lambda([this]() { return RootItems.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		]
	];
}

void SNiagaraDiffTree::SetRoot(const TSharedRef<FNiagaraDiffEntry>& InRoot)
{
	Root = InRoot;
	ParentByEntry.Reset();
	BuildParentMap(InRoot);
	NumDifferences = InRoot->CountDifferences(false);
	NumCosmeticDifferences = InRoot->CountDifferences(true) - NumDifferences;
	TreeView->ClearSelection();
	RefreshTree();
}

void SNiagaraDiffTree::BuildParentMap(const FEntryRef& Entry)
{
	for (const FEntryRef& Child : Entry->Children)
	{
		ParentByEntry.Add(&Child.Get(), Entry);
		BuildParentMap(Child);
	}
}

TSharedRef<SWidget> SNiagaraDiffTree::MakeNavigationButtons()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("PreviousDifference", "Previous difference"))
			.OnClicked(this, &SNiagaraDiffTree::SelectAdjacentDifference, -1)
			[
				SNew(SImage).Image(FAppStyle::GetBrush("BlueprintDif.PrevDiff")).ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("NextDifference", "Next difference"))
			.OnClicked(this, &SNiagaraDiffTree::SelectAdjacentDifference, 1)
			[
				SNew(SImage).Image(FAppStyle::GetBrush("BlueprintDif.NextDiff")).ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton).Text(LOCTEXT("ExpandAll", "Expand All")).OnClicked(this, &SNiagaraDiffTree::SetAllExpansion, true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton).Text(LOCTEXT("CollapseAll", "Collapse All")).OnClicked(this, &SNiagaraDiffTree::SetAllExpansion, false)
		];
}

TSharedRef<SWidget> SNiagaraDiffTree::MakeShowCosmeticToggle()
{
	return SNew(SCheckBox)
		.IsChecked_Lambda([this]() { return bShowCosmetic ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
		{
			bShowCosmetic = NewState == ECheckBoxState::Checked;
			RefreshTree();
		})
		.ToolTipText(LOCTEXT("ShowCosmeticTooltip", "Show changes that don't affect the simulated or rendered result, such as parent emitter versions or node positions."))
		[
			SNew(STextBlock).Text(LOCTEXT("ShowCosmetic", "Show cosmetic changes"))
		];
}

FText SNiagaraDiffTree::GetSummaryText() const
{
	if (NumCosmeticDifferences > 0 && !bShowCosmetic)
	{
		return FText::Format(LOCTEXT("SummaryWithHiddenFormat", "{0} difference(s), {1} cosmetic hidden"), NumDifferences, NumCosmeticDifferences);
	}
	return FText::Format(LOCTEXT("SummaryFormat", "{0} difference(s)"), NumDifferences + (bShowCosmetic ? NumCosmeticDifferences : 0));
}

TSharedRef<ITableRow> SNiagaraDiffTree::GenerateRow(FEntryRef Entry, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SNiagaraDiffTreePrivate::SDiffEntryRow, OwnerTable, Entry)
		.Chain(CanTake.IsBound() ? GetChain(&Entry.Get()) : TArray<const FNiagaraDiffEntry*>())
		.CanTake(CanTake)
		.OnTake(OnTake)
		.TakeIntoNew(bTakeIntoNew)
		.TakeToolTip(TakeToolTip);
}

TArray<const FNiagaraDiffEntry*> SNiagaraDiffTree::GetChain(const FNiagaraDiffEntry* Entry) const
{
	TArray<const FNiagaraDiffEntry*> Chain;
	for (const FNiagaraDiffEntry* Current = Entry; Current != nullptr && Current != Root.Get(); Current = ParentByEntry.FindRef(Current).Get())
	{
		Chain.Insert(Current, 0);
	}
	return Chain;
}

void SNiagaraDiffTree::OnTreeSelectionChanged(TSharedPtr<FNiagaraDiffEntry> SelectedEntry, ESelectInfo::Type SelectInfo)
{
	OnSelectionChanged.ExecuteIfBound(GetChain(SelectedEntry.Get()));
}

void SNiagaraDiffTree::GetEntryChildren(FEntryRef Entry, TArray<FEntryRef>& OutChildren) const
{
	for (const FEntryRef& Child : Entry->Children)
	{
		if (IsEntryVisible(*Child))
		{
			OutChildren.Add(Child);
		}
	}
}

bool SNiagaraDiffTree::IsEntryVisible(const FNiagaraDiffEntry& Entry) const
{
	return Entry.CountDifferences(bShowCosmetic) > 0;
}

void SNiagaraDiffTree::RefreshTree()
{
	RootItems.Reset();
	if (Root.IsValid())
	{
		GetEntryChildren(Root.ToSharedRef(), RootItems);
	}
	TreeView->RequestTreeRefresh();
	for (const FEntryRef& Item : RootItems)
	{
		SetExpansionRecursive(Item, true);
	}
}

FReply SNiagaraDiffTree::SetAllExpansion(bool bExpanded)
{
	for (const FEntryRef& Item : RootItems)
	{
		SetExpansionRecursive(Item, bExpanded);
	}
	return FReply::Handled();
}

void SNiagaraDiffTree::SetExpansionRecursive(const FEntryRef& Entry, bool bExpanded)
{
	TreeView->SetItemExpansion(Entry, bExpanded);
	for (const FEntryRef& Child : Entry->Children)
	{
		SetExpansionRecursive(Child, bExpanded);
	}
}

void SNiagaraDiffTree::GatherVisibleEntries(const FEntryRef& Entry, TArray<FEntryRef>& OutEntries) const
{
	if (!IsEntryVisible(*Entry))
	{
		return;
	}
	OutEntries.Add(Entry);
	for (const FEntryRef& Child : Entry->Children)
	{
		GatherVisibleEntries(Child, OutEntries);
	}
}

FReply SNiagaraDiffTree::SelectAdjacentDifference(int32 Direction)
{
	TArray<FEntryRef> Entries;
	for (const FEntryRef& Item : RootItems)
	{
		GatherVisibleEntries(Item, Entries);
	}
	if (Entries.IsEmpty())
	{
		return FReply::Handled();
	}

	// Walking tree order from the selection lets a selected container step to the differences beneath it.
	const TArray<FEntryRef> SelectedItems = TreeView->GetSelectedItems();
	const int32 SelectedIndex = SelectedItems.IsEmpty() ? INDEX_NONE : Entries.IndexOfByKey(SelectedItems[0]);
	const int32 StartIndex = SelectedIndex != INDEX_NONE ? SelectedIndex : (Direction > 0 ? -1 : Entries.Num());
	int32 NewIndex = INDEX_NONE;
	for (int32 Step = 1; Step <= Entries.Num(); ++Step)
	{
		const int32 CandidateIndex = (StartIndex + Step * Direction + 2 * Entries.Num()) % Entries.Num();
		if (Entries[CandidateIndex]->Kind != ENiagaraDiffKind::Container)
		{
			NewIndex = CandidateIndex;
			break;
		}
	}
	if (NewIndex == INDEX_NONE)
	{
		return FReply::Handled();
	}

	const FEntryRef& Target = Entries[NewIndex];
	for (TSharedPtr<FNiagaraDiffEntry> Parent = ParentByEntry.FindRef(&Target.Get()); Parent.IsValid() && Parent != Root; Parent = ParentByEntry.FindRef(Parent.Get()))
	{
		TreeView->SetItemExpansion(Parent.ToSharedRef(), true);
	}
	TreeView->SetSelection(Target);
	TreeView->RequestScrollIntoView(Target);
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
