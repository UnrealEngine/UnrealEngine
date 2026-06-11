// Copyright Epic Games, Inc. All Rights Reserved.

#include "SVerseTagEditWidget.h"

#include "Containers/VersePath.h"
#include "Editor.h"
#include "Editor/EditorEngine.h" // FAssetReferenceFilterContext
#include "HAL/IConsoleManager.h" // FAutoConsoleVariableRef
#include "IVerseTagHolder.h"
#include "IVerseTagsModule.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "SolarisEditorUtils.h"
#include "Tag.h" // UVerseTagBase
#include "TagRegistrationHandler.h"
#include "VerseTagTypeInfo.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseTagEditWidget"

namespace UE::VerseTagsEditorUIUtil
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
bool GVerseTagWidgetShowEpicInternalTags = false;
static FAutoConsoleVariableRef CVarVerseTagWidgetShowEpicInternalTags(
	TEXT("Verse.TagWidget.ShowEpicInternalTags"),
	GVerseTagWidgetShowEpicInternalTags,
	TEXT("If true epic internal tags are shown in the tag widget UI.\n"),
	ECVF_Default);
#endif

void SVerseTagEditWidget::Construct(const FArguments& InArgs, const TArray<TSharedPtr<IVerseTagHolder>>& TagHoldersIn)
{
	TagHolders = TagHoldersIn;

	bReadOnly = InArgs._ReadOnly;
	bMultiSelect = InArgs._MultiSelect;
	OnTagChanged = InArgs._OnTagChanged;
	MaxHeight = InArgs._MaxHeight;
	InitializeAssetReferenceFilterContext = InArgs._InitializeAssetReferenceFilterContext;

	GetRootTags(TagItems);
	
	// Tag the assets as transactional so they can support undo/redo
	for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (TagHolder && TagHolder->IsValid())
		{
			TagHolder->MarkAsTransactionalForTagChange();
		}
	}

	auto GenerateContentsWidget = [this]()
	{
		TSharedPtr<SWidget> Ret;
		if (this->TagItems.IsEmpty())
		{
			Ret = SNew(STextBlock)
				.Text(LOCTEXT("VerseTagWidget_EmptyTagList", "Define new verse tag types in a verse file in order for them to appear here."));
		}
		else
		{
			Ret = SAssignNew(TagTreeWidget, STreeView< TSharedRef<FVerseTagNode> >)
				.TreeItemsSource(&this->TagItems)
				.OnGenerateRow(this, &SVerseTagEditWidget::OnGenerateRow)
				.OnGetChildren(this, &SVerseTagEditWidget::OnGetChildren)
				.SelectionMode(ESelectionMode::Multi);
		}

		return Ret.ToSharedRef();
	};

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SVerticalBox)

			// Tag tree controls
			+ SVerticalBox::Slot()
			.AutoHeight()
			.VAlign(VAlign_Top)
			[
				SNew(SHorizontalBox)

				// Expand All nodes
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.OnClicked(this, &SVerseTagEditWidget::OnExpandAllClicked)
					.Text(LOCTEXT("VerseTagWidget_ExpandAll", "Expand All"))
				]

				// Collapse All nodes
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.OnClicked(this, &SVerseTagEditWidget::OnCollapseAllClicked)
					.Text(LOCTEXT("VerseTagWidget_CollapseAll", "Collapse All"))
				]

				// Clear selections
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.IsEnabled(this, &SVerseTagEditWidget::CanSelectTags)
					.OnClicked(this, &SVerseTagEditWidget::OnClearAllClicked)
					.Text(LOCTEXT("VerseTagWidget_ClearAll", "Clear All"))
					.Visibility(this, &SVerseTagEditWidget::DetermineClearSelectionVisibility)
				]

				// Search
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.FillWidth(1.f)
				.Padding(5, 1, 5, 1)
				[
					SAssignNew(SearchTagBox, SSearchBox)
						.HintText(LOCTEXT("VerseTagWidget_SearchBoxHint", "Search Tags"))
						.OnTextChanged(this, &SVerseTagEditWidget::OnFilterTextChanged)
				]
			]

			// Tags tree
			+ SVerticalBox::Slot()
			.MaxHeight(MaxHeight)
			[
				SAssignNew(TagTreeContainerWidget, SBorder)
				.Padding(FMargin(4.f))
				[
					GenerateContentsWidget()
				]
			]
		]
	];

	// Force the entire tree collapsed to start
	SetTagTreeItemExpansion(false);

	VerifyAssetTagValidity();
}

TSharedPtr<SWidget> SVerseTagEditWidget::GetWidgetToFocusOnOpen()
{
	return SearchTagBox;
}

FVector2D SVerseTagEditWidget::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	FVector2D WidgetSize = SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier);
	const FVector2D TagTreeContainerSize = TagTreeContainerWidget->GetDesiredSize();

	if (TagTreeContainerSize.Y < MaxHeight)
	{
		WidgetSize.Y += MaxHeight - TagTreeContainerSize.Y;
	}

	return WidgetSize;
}

void SVerseTagEditWidget::OnFilterTextChanged(const FText& InFilterText)
{
	FilterString = InFilterText.ToString();

	FilterTagTree();
}

bool SVerseTagEditWidget::FilterChildrenCheck(TSharedRef<FVerseTagNode> InItem)
{
	auto FilterChildrenCheck_Recursive = ([this, &InItem]()
		{
			for (const TSharedRef<FVerseTagNode>& ChildNode : InItem->GetChildTagNodes())
			{
				if (FilterChildrenCheck(ChildNode))
				{
					return true;
				}
			}
			return false;
		});

	if (InItem->GetTagDisplayName().ToString().Contains(FilterString))
	{
		return true;
	}

	return FilterChildrenCheck_Recursive();
}

void SVerseTagEditWidget::RefreshTags()
{
	GetRootTags(TagItems);
	FilterTagTree();
}

void SVerseTagEditWidget::FilterTagTree()
{
	if (!TagTreeWidget.IsValid())
	{
		return;
	}

	if (FilterString.IsEmpty())
	{
		TagTreeWidget->SetTreeItemsSource(&TagItems);

		for (const TSharedRef<FVerseTagNode>& TagItem : TagItems)
		{
			SetDefaultTagNodeItemExpansion(TagItem);
		}
	}
	else
	{
		FilteredTagItems.Empty();

		for (const TSharedRef<FVerseTagNode>& TagItem : TagItems)
		{
			if (FilterChildrenCheck(TagItem))
			{
				FilteredTagItems.Add(TagItem);
				SetTagNodeItemExpansion(TagItem, true);
			}
			else
			{
				SetTagNodeItemExpansion(TagItem, false);
			}
		}
		TagTreeWidget->SetTreeItemsSource(&FilteredTagItems);
	}
	TagTreeWidget->RequestTreeRefresh();
}

void SVerseTagEditWidget::GetRootTags(TArray<TSharedRef<FVerseTagNode>>& OutItems) const
{
	OutItems.Empty();
	TArray<TSharedRef<FVerseTagNode>> UnfilteredResults;

	IVerseTagsModule& Module = FModuleManager::GetModuleChecked<IVerseTagsModule>("VerseTags");
	if (UTagRegistrationHandler* TagRegistrationHandler = Module.GetTagRegistrationHandler())
	{
		UnfilteredResults = TagRegistrationHandler->GetRootTags();
		OutItems.Reserve(UnfilteredResults.Num());

		FAssetReferenceFilterContext AssetReferenceFilterContext;
		InitializeAssetReferenceFilterContext.ExecuteIfBound(AssetReferenceFilterContext);

		TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = GEditor ? GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext) : nullptr;
		if (AssetReferenceFilter.IsValid())
		{
			for (const TSharedRef<FVerseTagNode>& Node : UnfilteredResults)
			{
				const FVerseTagTypeInfo& CompleteTag = Node->GetCompleteTag();
				if ((CompleteTag.IsEpicInternal() == false || FSolarisEditorUtils::ShouldShowEpicDeveloperModeForCurrentProject() || GVerseTagWidgetShowEpicInternalTags) 
					&& AssetReferenceFilter->PassesFilter(FAssetData(CompleteTag.GetInternalType())))
				{
					OutItems.Add(Node);
				}
			}
		}
	}

	SortNodes(OutItems);
}

void SVerseTagEditWidget::OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags)
{
	GetRootTags(TagItems);
	RefreshTags();
	VerifyAssetTagValidity();
}

EVisibility SVerseTagEditWidget::DetermineClearSelectionVisibility() const
{
	return CanSelectTags() ? EVisibility::Visible : EVisibility::Collapsed;
}

void SVerseTagEditWidget::VerifyAssetTagValidity()
{
	// Find and remove any tags on the asset that are no longer valid
	for (int32 ContainerIdx = 0; ContainerIdx < TagHolders.Num(); ++ContainerIdx)
	{
		if (TagHolders[ContainerIdx].IsValid() && TagHolders[ContainerIdx]->IsValid())
		{
			TArray<FVerseTagTypeInfo> TagTypeInfos;
			TagHolders[ContainerIdx]->GetValidTagTypeInfos(TagTypeInfos);
			for (const FVerseTagTypeInfo& T : TagTypeInfos)
			{
				if (!T.IsInstantiable())
				{
					TagHolders[ContainerIdx]->RemoveTag(T);
				}
			}
		}
	}
	
	OnTagChanged.ExecuteIfBound();
}

TSharedRef<ITableRow> SVerseTagEditWidget::OnGenerateRow(TSharedRef<FVerseTagNode> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow< TSharedRef<FVerseTagNode> >, OwnerTable)
		.Style(FAppStyle::Get(), "GameplayTagTreeView")
		[
			SNew(SHorizontalBox)

			// Tag Selection
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Left)
			[
				SNew(SCheckBox)
				.OnCheckStateChanged(this, &SVerseTagEditWidget::OnTagCheckStatusChanged, InItem)
				.IsChecked(this, &SVerseTagEditWidget::IsTagChecked, InItem)
				.ToolTipText(InItem->GetTagVersePath().AsText())
				.IsEnabled(this, &SVerseTagEditWidget::IsTagEnabled, InItem)
				.Visibility(EVisibility::Visible)
				[
					SNew(STextBlock)
					.Text(InItem->GetTagDisplayName())
				]
			]
		];
}

void SVerseTagEditWidget::OnGetChildren(TSharedRef<FVerseTagNode> InItem, TArray< TSharedRef<FVerseTagNode> >& OutChildren)
{
	TArray< TSharedRef<FVerseTagNode> > FilteredChildren;
	if (FilterString.IsEmpty())
	{
		FilteredChildren = InItem->GetChildTagNodes();
	}
	else
	{
		for (const TSharedRef<FVerseTagNode>& ChildNode : InItem->GetChildTagNodes())
		{
			if (FilterChildrenCheck(ChildNode))
			{
				FilteredChildren.Add(ChildNode);
			}
		}
	}

	SortNodes(FilteredChildren);

	OutChildren += FilteredChildren;
}

void SVerseTagEditWidget::SortNodes(TArray<TSharedRef<FVerseTagNode>>& Nodes)
{
	Nodes.Sort([](const TSharedRef<FVerseTagNode>& Lhs, const TSharedRef<FVerseTagNode>& Rhs)
		{
			int32 Result = Lhs->GetTagDisplayName().CompareToCaseIgnored(Rhs->GetTagDisplayName());
			if (Result == 0)
			{
				Result = Lhs->GetTagVersePath().Compare(Rhs->GetTagVersePath());
			}
			return Result < 0;
		});
}

void SVerseTagEditWidget::OnTagCheckStatusChanged(ECheckBoxState NewCheckState, TSharedRef<FVerseTagNode> NodeChanged)
{
	if (NewCheckState == ECheckBoxState::Checked)
	{
		OnTagChecked(NodeChanged);
	}
	else if (NewCheckState == ECheckBoxState::Unchecked)
	{
		OnTagUnchecked(NodeChanged);
	}
}

ECheckBoxState SVerseTagEditWidget::IsTagChecked(TSharedRef<FVerseTagNode> Node) const
{
	const FVerseTagTypeInfo& TagType = Node->GetCompleteTag();
	int32 NumValidAssets = 0;
	int32 NumAssetsTagIsAppliedTo = 0;

	for (const TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (ensure(TagHolder.IsValid()) && TagHolder->IsValid())
		{
			NumValidAssets++;
			if (TagHolder->ContainsTag(TagType))
			{
				++NumAssetsTagIsAppliedTo;
			}
		}
	}

	return (NumAssetsTagIsAppliedTo == 0 ? ECheckBoxState::Unchecked :
		((NumAssetsTagIsAppliedTo == NumValidAssets) ? ECheckBoxState::Checked : ECheckBoxState::Undetermined));
}

bool SVerseTagEditWidget::IsTagEnabled(TSharedRef<FVerseTagNode> Node) const
{
	return CanSelectTags() && Node->GetCompleteTag().IsInstantiable();
}

void SVerseTagEditWidget::OnTagChecked(TSharedRef<FVerseTagNode> NodeChecked)
{
	TSharedPtr<FVerseTagNode> CurNode(NodeChecked);
	if (!CurNode.IsValid())
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("AddTag_Transaction", "Add Verse Tag"));
	for (const TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (ensure(TagHolder.IsValid()) && TagHolder->IsValid())
		{
			if (!bMultiSelect)
			{
				TagHolder->ClearTags();
			}
			TagHolder->AddTag(CurNode->GetCompleteTag());
		}
	}

	OnTagChanged.ExecuteIfBound();
}

void SVerseTagEditWidget::OnTagUnchecked(TSharedRef<FVerseTagNode> NodeUnchecked)
{
	FScopedTransaction Transaction(LOCTEXT("RemoveTag_Transaction", "Remove Verse Tag"));
	for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (ensure(TagHolder.IsValid()) && TagHolder->IsValid())
		{
			TagHolder->RemoveTag(NodeUnchecked->GetCompleteTag());

			// Currently, our approach is to leave the parent tag checked.
			TSharedPtr<FVerseTagNode> ParentNode = NodeUnchecked->GetParentTagNode();
			if (ParentNode.IsValid())
			{
				// The ContainsTag below will match descendants, so this skips the addition if the parent
				//  is already implicitly present due to a different descendant.
				if (ParentNode->GetCompleteTag().IsInstantiable() && !TagHolder->ContainsTag(ParentNode->GetCompleteTag()))
				{
					TagHolder->AddTag(ParentNode->GetCompleteTag());
				}
			}

			for (const TSharedRef<FVerseTagNode>& ChildNode : NodeUnchecked->GetChildTagNodes())
			{
				UncheckChildren(ChildNode, *TagHolder);
			}
		}
	}

	OnTagChanged.ExecuteIfBound();
}

void SVerseTagEditWidget::UncheckChildren(TSharedRef<FVerseTagNode> NodeUnchecked, IVerseTagHolder& TagHolder)
{
	TagHolder.RemoveTag(NodeUnchecked->GetCompleteTag());
	for (const TSharedRef<FVerseTagNode>& ChildNode : NodeUnchecked->GetChildTagNodes())
	{
		UncheckChildren(ChildNode, TagHolder);
	}
}

FReply SVerseTagEditWidget::OnClearAllClicked()
{
	FScopedTransaction Transaction(LOCTEXT("RemoveAllTags_Transaction", "Clear All Verse Tags"));

	for (const TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (ensure(TagHolder.IsValid()) && TagHolder->IsValid())
		{
			TagHolder->ClearTags();
		}
	}

	OnTagChanged.ExecuteIfBound();
	return FReply::Handled();
}

FReply SVerseTagEditWidget::OnExpandAllClicked()
{
	SetTagTreeItemExpansion(true);
	return FReply::Handled();
}

FReply SVerseTagEditWidget::OnCollapseAllClicked()
{
	SetTagTreeItemExpansion(false);
	return FReply::Handled();
}

void SVerseTagEditWidget::SetTagTreeItemExpansion(bool bExpand)
{
	for (const TSharedRef<FVerseTagNode>& TagItem : TagItems)
	{
		SetTagNodeItemExpansion(TagItem, bExpand);
	}
}

void SVerseTagEditWidget::SetTagNodeItemExpansion(TSharedRef<FVerseTagNode> Node, bool bExpand)
{
	if (TagTreeWidget.IsValid())
	{
		TagTreeWidget->SetItemExpansion(Node, bExpand);
		for (const TSharedRef<FVerseTagNode>& ChildTag : Node->GetChildTagNodes())
		{
			SetTagNodeItemExpansion(ChildTag, bExpand);
		}
	}
}

void SVerseTagEditWidget::SetDefaultTagNodeItemExpansion(TSharedRef<FVerseTagNode> Node)
{
	if (TagTreeWidget.IsValid())
	{
		const bool bExpanded = (IsTagChecked(Node) == ECheckBoxState::Checked);
		TagTreeWidget->SetItemExpansion(Node, bExpanded);
		for (const TSharedRef<FVerseTagNode>& ChildTag : Node->GetChildTagNodes())
		{
			SetDefaultTagNodeItemExpansion(ChildTag);
		}
	}
}

bool SVerseTagEditWidget::CanSelectTags() const
{
	return !bReadOnly;
}
}//end UE::VerseTagsEditorUIUtil

#undef LOCTEXT_NAMESPACE
