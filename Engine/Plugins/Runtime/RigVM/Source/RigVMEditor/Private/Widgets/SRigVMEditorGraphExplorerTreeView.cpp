// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SRigVMEditorGraphExplorerTreeView.h"
#include "Editor/RigVMEditor.h"
#include "Widgets/SRigVMEditorGraphExplorer.h"

#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/SRichTextBlock.h"

#define LOCTEXT_NAMESPACE "SRigVMEditorGraphExplorerTreeView"

static const FString GraphsSectionName = TEXT("Graphs");

void SRigVMEditorGraphExplorerItem::Construct(const FArguments& InArgs,
                                              const TSharedRef<STableViewBase>& InOwnerTable,
                                              TSharedRef<FRigVMEditorGraphExplorerTreeElement> InElement,
                                              TSharedPtr<SRigVMEditorGraphExplorerTreeView> InTreeView)
{
	WeakExplorerElement = InElement;
	Delegates = InTreeView->GetRigTreeDelegates();
	OnAddClickedOnSection = InArgs._OnAddClickedOnSection;

	FSlateFontInfo NameFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);

	if (InElement->Key.Type == ERigVMExplorerElementType::Section)
	{
		STableRow<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::Construct(
		STableRow<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::FArguments()
		.ShowWires(true)
		.Padding(FMargin(0.0f, 2.0f, .0f, 0.0f))
		.Content()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header")) // SCategoryHeaderTableRow::GetBackgroundImage
			.Padding(FMargin(3.0f, 5.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(SRichTextBlock)
					.Text(FText::FromString(InElement->Key.Name))
					.TransformPolicy(ETextTransformPolicy::ToUpper)
					.DecoratorStyleSet(&FAppStyle::Get())
					.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Right)
				.Padding(FMargin(0,0,2,0))
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(1, 0))
					.ForegroundColor(FAppStyle::GetSlateColor("DefaultForeground"))
					.OnClicked(this, &SRigVMEditorGraphExplorerItem::OnAddButtonClickedOnSection, InElement)
					// .IsEnabled(this, &SRigVMEditorGraphExplorer::CanAddNewElementToSection, InSectionID)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush(TEXT("Icons.PlusCircle")))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.ToolTipText(LOCTEXT("AddNewGraphTooltip", "Create a new graph"))
					]
				]
			]
			
		], InOwnerTable);
	}
	else
	{
		STableRow<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::Construct(
		   STableRow<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::FArguments()
		   .ShowWires(true)
		   .Content()
		   [
			   SNew(SHorizontalBox)
			   + SHorizontalBox::Slot()
			   .AutoWidth()
			   .VAlign(VAlign_Center)
			   [
				   CreateIconWidget(InElement->Key)
			   ]
			   + SHorizontalBox::Slot()
			   .FillWidth(1.f)
			   .VAlign(VAlign_Center)
			   .Padding(/* horizontal */ 3.0f, /* vertical */ 3.0f)
			   [
				   CreateTextSlotWidget(InElement->Key, InTreeView->FilterText)
			   ]
		   ], InOwnerTable);
	}

	if(WeakExplorerElement.IsValid() && InlineRenameWidget.IsValid())
	{
		WeakExplorerElement.Pin()->OnRenameRequested.BindSP(InlineRenameWidget.Get(), &SInlineEditableTextBlock::EnterEditingMode);
	}
}

TSharedRef<SWidget> SRigVMEditorGraphExplorerItem::CreateIconWidget(const FRigVMExplorerElementKey& Key)
{
	TSharedPtr<SWidget> IconWidget;

	if (Key.Type == ERigVMExplorerElementType::Graph)
	{
		IconWidget = SNew(SImage)
			.Image(Delegates.GetGraphIcon(Key.Name));
	}
	else if(Key.Type == ERigVMExplorerElementType::Event)
	{
		static FSlateIcon EventIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.Event_16x");
		IconWidget = SNew(SImage)
			.Image(EventIcon.GetIcon());
	}

	if (IconWidget.IsValid())
	{
		return IconWidget.ToSharedRef();
	}
	else
	{
		return SNullWidget::NullWidget;
	}
}

TSharedRef<SWidget> SRigVMEditorGraphExplorerItem::CreateTextSlotWidget(const FRigVMExplorerElementKey& Key, const FText& InHighlightText)
{
	TSharedPtr<SInlineEditableTextBlock> EditableTextElement = SNew(SInlineEditableTextBlock)
		.Text(this, &SRigVMEditorGraphExplorerItem::GetDisplayText)
		.HighlightText(InHighlightText)
		.ToolTipText(this, &SRigVMEditorGraphExplorerItem::GetItemTooltip)
		.OnVerifyTextChanged(this, &SRigVMEditorGraphExplorerItem::OnVerifyNameChanged)
		.OnTextCommitted(this, &SRigVMEditorGraphExplorerItem::OnNameCommitted);

	InlineRenameWidget = EditableTextElement.ToSharedRef();

	return InlineRenameWidget.ToSharedRef();
}

FText SRigVMEditorGraphExplorerItem::GetDisplayText() const
{
	FText DisplayText;
	if (!WeakExplorerElement.IsValid())
	{
		return DisplayText;
	}
	TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Element = WeakExplorerElement.Pin();

	switch (Element->Key.Type)
	{
		case ERigVMExplorerElementType::Graph:
			{
				return Delegates.GetGraphDisplayName(Element->Key.Name);
			}
		case ERigVMExplorerElementType::Event:
			{
				return Delegates.GetEventDisplayName(Element->Key.Name);
			}
	}
	
	return DisplayText;
}

FText SRigVMEditorGraphExplorerItem::GetItemTooltip() const
{
	FText Tooltip;
	if (!WeakExplorerElement.IsValid())
	{
		return Tooltip;
	}
	TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Element = WeakExplorerElement.Pin();

	switch (Element->Key.Type)
	{
		case ERigVMExplorerElementType::Graph:
			{
				return Delegates.GetGraphTooltip(Element->Key.Name);
			}
		case ERigVMExplorerElementType::Event:
			{
				return Delegates.GetEventDisplayName(Element->Key.Name);
			}
	}
	
	return Tooltip;
}

bool SRigVMEditorGraphExplorerItem::OnVerifyNameChanged(const FText& InText, FText& OutErrorMessage)
{
	FString NewName = InText.ToString();
	const FRigVMExplorerElementKey OldKey = WeakExplorerElement.Pin()->Key;

	switch (OldKey.Type)
	{
		case Section:
			{
				break;
			}
		case Graph:
			{
				return Delegates.CanRenameGraph(OldKey.Name, *NewName, OutErrorMessage);
				break;
			}
	}
	return false;
}

void SRigVMEditorGraphExplorerItem::OnNameCommitted(const FText& InText, ETextCommit::Type InCommitType) const
{
	// for now only allow enter
	if (InCommitType == ETextCommit::OnEnter)
	{
		FString NewName = InText.ToString();
		const FRigVMExplorerElementKey OldKey = WeakExplorerElement.Pin()->Key;

		switch (OldKey.Type)
		{
			case Section:
				{
					break;
				}
			case Graph:
				{
					Delegates.RenameGraph(OldKey.Name, *NewName);
					break;
				}
		}
	}
}

FReply SRigVMEditorGraphExplorerItem::OnAddButtonClickedOnSection(TSharedRef<FRigVMEditorGraphExplorerTreeElement> InElement)
{
	if (OnAddClickedOnSection.IsBound())
	{
		return OnAddClickedOnSection.Execute(InElement->Key);
	}
	return FReply::Unhandled();
}

TSharedRef<ITableRow> FRigVMEditorGraphExplorerTreeElement::MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable,
	TSharedRef<FRigVMEditorGraphExplorerTreeElement> InElement, TSharedPtr<SRigVMEditorGraphExplorerTreeView> InTreeView)
{
	return SNew(SRigVMEditorGraphExplorerItem, InOwnerTable, InElement, InTreeView)
	.OnAddClickedOnSection(InTreeView.Get(), &SRigVMEditorGraphExplorerTreeView::OnAddButtonClickedOnSection);
}

void FRigVMEditorGraphExplorerTreeElement::RequestRename()
{
	OnRenameRequested.ExecuteIfBound();
}

void SRigVMEditorGraphExplorerTreeView::Construct(const FArguments& InArgs)
{
	Delegates = InArgs._RigTreeDelegates;
	
	STreeView<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::FArguments SuperArgs;
	SuperArgs.TreeItemsSource(&RootElements);
	SuperArgs.SelectionMode(ESelectionMode::Multi);
	SuperArgs.OnGenerateRow(this, &SRigVMEditorGraphExplorerTreeView::MakeTableRowWidget);
	SuperArgs.OnGetChildren(this, &SRigVMEditorGraphExplorerTreeView::HandleGetChildrenForTree);
	SuperArgs.HighlightParentNodesForSelection(true);
	SuperArgs.AllowInvisibleItemSelection(true);  //without this we deselect everything when we filter or we collapse
	SuperArgs.OnGeneratePinnedRow(this, &SRigVMEditorGraphExplorerTreeView::MakeTableRowWidget);
	SuperArgs.OnMouseButtonClick(this, &SRigVMEditorGraphExplorerTreeView::OnItemClicked);
	SuperArgs.OnMouseButtonDoubleClick(this, &SRigVMEditorGraphExplorerTreeView::OnItemDoubleClicked);
	SuperArgs.OnSelectionChanged(FOnGraphExplorerSelectionChanged::CreateRaw(&Delegates, &FRigVMEditorGraphExplorerTreeDelegates::HandleSelectionChanged));
	SuperArgs.OnContextMenuOpening(FOnRequestContextMenu::CreateRaw(&Delegates, &FRigVMEditorGraphExplorerTreeDelegates::RequestContextMenu));

	STreeView<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::Construct(SuperArgs);
}

void SRigVMEditorGraphExplorerTreeView::RefreshTreeView(bool bRebuildContent)
{
	TArray<FRigVMExplorerElementKey> Selection;
	FString FilterTextStr = FilterText.ToString();
	
	if(bRebuildContent)
	{
		// store expansion state
		TMap<FRigVMExplorerElementKey, bool> ExpansionState;
		for (TPair<FRigVMExplorerElementKey, TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> Pair : ElementMap)
		{
			ExpansionState.FindOrAdd(Pair.Key) = IsItemExpanded(Pair.Value);
		}

		Selection = GetSelectedKeys();

		// internally save expansion states before rebuilding the tree, so the states can be restored later
		SaveAndClearSparseItemInfos();
		
		RootElements.Reset();
		ElementMap.Reset();
		ParentMap.Reset();

		// Add Elements
		{
			// GRAPHS section
			FRigVMExplorerElementKey SectionKey(ERigVMExplorerElementType::Section, GraphsSectionName);
			TSharedPtr<FRigVMEditorGraphExplorerTreeElement> SectionItem = MakeShared<FRigVMEditorGraphExplorerTreeElement>(SectionKey, SharedThis(this));
			ElementMap.Add(SectionKey, SectionItem);
			RootElements.Add(SectionItem);
			SetItemExpansion(SectionItem, true);

			TArray<const URigVMGraph*> Graphs = Delegates.GetRootGraphs();
			for (const URigVMGraph* Graph : Graphs)
			{
				FRigVMExplorerElementKey Key(ERigVMExplorerElementType::Graph, Graph->GetNodePath());
				ParentMap.Add(Key, SectionKey);
			}
			
			// Add Graphs to section
			for (int32 i=0; i<Graphs.Num(); ++i)
			{
				const URigVMGraph* Graph = Graphs[i];
				
				FRigVMExplorerElementKey Key(ERigVMExplorerElementType::Graph, Graph->GetNodePath());
				
				TSharedPtr<FRigVMEditorGraphExplorerTreeElement> NewItem = MakeShared<FRigVMEditorGraphExplorerTreeElement>(Key, SharedThis(this));
				ElementMap.Add(Key, NewItem);
				SetItemExpansion(NewItem, true);

				TArray<const URigVMGraph*> ChildrenGraphs = Delegates.GetChildrenGraphs(Key.Name);
				for (const URigVMGraph* Child : ChildrenGraphs)
				{
					FRigVMExplorerElementKey ChildKey(ERigVMExplorerElementType::Graph, Child->GetNodePath());
					ParentMap.Add(ChildKey, Key);
					Graphs.Add(Child);
				}

				TArray<URigVMNode*> EventNodes = Delegates.GetEventNodesInGraph(Key.Name);
				for (const URigVMNode* EventNode : EventNodes)
				{
					
					FRigVMExplorerElementKey EventKey(ERigVMExplorerElementType::Event, EventNode->GetNodePath());
					ParentMap.Add(EventKey, Key);
					TSharedPtr<FRigVMEditorGraphExplorerTreeElement> EventItem = MakeShared<FRigVMEditorGraphExplorerTreeElement>(EventKey, SharedThis(this));
					ElementMap.Add(EventKey, EventItem);
					NewItem->Children.Add(EventItem);
				}

				FRigVMExplorerElementKey ParentKey = ParentMap.FindChecked(Key);
				TSharedPtr<FRigVMEditorGraphExplorerTreeElement> ParentItem = ElementMap.FindChecked(ParentKey);

				ParentItem->Children.Add(NewItem);
			}
		}

		// Filter Items
		if (!FilterText.IsEmpty())
		{
			for (TSharedPtr<FRigVMEditorGraphExplorerTreeElement> RootElement : RootElements)
			{
				struct Local
				{
					static bool ChildNameSatisfiesFilter(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement, const FString& InFilterText, FRigVMEditorGraphExplorerTreeDelegates& Delegates)
					{
						FText DisplayName;
						switch (InElement->Key.Type)
						{
						case Graph:
							{
								DisplayName = Delegates.GetGraphDisplayName(InElement->Key.Name);
								break;
							}
						case Event:
							{
								DisplayName = Delegates.GetEventDisplayName(InElement->Key.Name);
								break;
							}
						}
						
						if (InFilterText.IsEmpty() || DisplayName.ToString().Contains(InFilterText))
						{
							return true;
						}
						return false;
					}
					
					static bool HasVisibleChildren(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement, const FString& InFilterText, FRigVMEditorGraphExplorerTreeDelegates& Delegates)
					{
						TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> NewChildren;
						NewChildren.Reserve(InElement->Children.Num());
						for (TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Child : InElement->Children)
						{
							if (HasVisibleChildren(Child, InFilterText, Delegates) || ChildNameSatisfiesFilter(Child, InFilterText, Delegates))
							{
								NewChildren.Add(Child);
							}
						}
						InElement->Children = NewChildren;
						return !NewChildren.IsEmpty();
					}
				};
				TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> NewChildren;
				NewChildren.Reserve(RootElement->Children.Num());
				for (TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Child : RootElement->Children)
				{
					if (Local::HasVisibleChildren(Child, FilterTextStr, Delegates) || Local::ChildNameSatisfiesFilter(Child, FilterTextStr, Delegates))
					{
						NewChildren.Add(Child);
					}
				}
				RootElement->Children = NewChildren;
			}
		}


		// expand all elements upon the initial construction of the tree
		if (ExpansionState.Num() == 0)
		{
			for (TSharedPtr<FRigVMEditorGraphExplorerTreeElement> RootElement : RootElements)
			{
				SetExpansionRecursive(RootElement, false, true);
			}
		}
		// expand any new items
		else if (ExpansionState.Num() < ElementMap.Num())
		{
			for (const TPair<FRigVMExplorerElementKey, TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>& Element : ElementMap)
			{
				if (!ExpansionState.Contains(Element.Key))
				{
					SetItemExpansion(Element.Value, true);
				}
			}
		}

		// restore infos
		for (const TPair<FRigVMExplorerElementKey, TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>& Pair : ElementMap)
		{
			RestoreSparseItemInfos(Pair.Value);
		}
	}


	RequestTreeRefresh();
	{
		TGuardValue<bool> Guard(Delegates.bSuspendSelectionDelegate, true);
		ClearSelection();

		if(!Selection.IsEmpty())
		{
			TArray<FRigVMExplorerElementKey> SelectedElements;
			for(const FRigVMExplorerElementKey& SelectedPath : Selection)
			{
				SelectedElements.Add(SelectedPath);
			}
			if(!SelectedElements.IsEmpty())
			{
				SetSelection(SelectedElements);
			}
		}

		Selection = GetSelectedKeys();
	}
}

TSharedRef<ITableRow> SRigVMEditorGraphExplorerTreeView::MakeTableRowWidget(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InItem,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	return InItem->MakeTreeRowWidget(OwnerTable, InItem.ToSharedRef(), SharedThis(this));
}

void SRigVMEditorGraphExplorerTreeView::SetExpansionRecursive(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement, bool bTowardsParent, bool bShouldBeExpanded)
{
	SetItemExpansion(InElement, bShouldBeExpanded);

	if (bTowardsParent)
	{
		if (const FRigVMExplorerElementKey* ParentKey = ParentMap.Find(InElement->Key))
		{
			if (TSharedPtr<FRigVMEditorGraphExplorerTreeElement>* ParentItem = ElementMap.Find(*ParentKey))
			{
				SetExpansionRecursive(*ParentItem, bTowardsParent, bShouldBeExpanded);
			}
		}
	}
	else
	{
		for (int32 ChildIndex = 0; ChildIndex < InElement->Children.Num(); ++ChildIndex)
		{
			SetExpansionRecursive(InElement->Children[ChildIndex], bTowardsParent, bShouldBeExpanded);
		}
	}
}

void SRigVMEditorGraphExplorerTreeView::HandleGetChildrenForTree(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InItem,
	TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>& OutChildren)
{
	OutChildren = InItem.Get()->Children;
}

TArray<FRigVMExplorerElementKey> SRigVMEditorGraphExplorerTreeView::GetSelectedKeys() const
{
	TArray<FRigVMExplorerElementKey> Keys;
	TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> SelectedElements = GetSelectedItems();
	for(const TSharedPtr<FRigVMEditorGraphExplorerTreeElement>& SelectedElement : SelectedElements)
	{
		if (SelectedElement.IsValid())
		{
			Keys.AddUnique(SelectedElement->Key);
		}
	}
	return Keys;
}

void SRigVMEditorGraphExplorerTreeView::SetSelection(TArray<FRigVMExplorerElementKey>& InSelectedKeys)
{
	ClearSelection();
	TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> Selection;
	for (const FRigVMExplorerElementKey& Key : InSelectedKeys)
	{
		if (TSharedPtr<FRigVMEditorGraphExplorerTreeElement>* Element = ElementMap.Find(Key))
		{
			Selection.Add(*Element);
		}
	}
	SetItemSelection(Selection, true, ESelectInfo::Direct);
}

TSharedPtr<FRigVMEditorGraphExplorerTreeElement> SRigVMEditorGraphExplorerTreeView::FindElement(const FRigVMExplorerElementKey& Key)
{
	if (TSharedPtr<FRigVMEditorGraphExplorerTreeElement>* Element = ElementMap.Find(Key))
	{
		return *Element;
	}
	return nullptr;
}

void SRigVMEditorGraphExplorerTreeView::OnItemClicked(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement)
{
	switch(InElement->Key.Type)
	{
		case Section:
			{
				FRigVMExplorerElementKey SectionKey(ERigVMExplorerElementType::Section, GraphsSectionName);
				TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Section = ElementMap.FindChecked(SectionKey);
				SetItemExpansion(Section, !IsItemExpanded(Section));
				break;
			}
		case Graph:
			{
				Delegates.GraphClicked(InElement->Key.Name);
				break;
			}
		case Event:
			{
				Delegates.EventClicked(InElement->Key.Name);
			}
	}
}

void SRigVMEditorGraphExplorerTreeView::OnItemDoubleClicked(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement)
{
	switch(InElement->Key.Type)
	{
		case Section:
			{
				break;
			}
		case Graph:
			{
				Delegates.GraphDoubleClicked(InElement->Key.Name);
				break;
			}
		case Event:
			{
				Delegates.EventDoubleClicked(InElement->Key.Name);
			}
	}
}

FReply SRigVMEditorGraphExplorerTreeView::OnAddButtonClickedOnSection(const FRigVMExplorerElementKey& InSectionKey)
{
	if (InSectionKey.Name == GraphsSectionName)
	{
		Delegates.CreateGraph();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

#undef LOCTEXT_NAMESPACE