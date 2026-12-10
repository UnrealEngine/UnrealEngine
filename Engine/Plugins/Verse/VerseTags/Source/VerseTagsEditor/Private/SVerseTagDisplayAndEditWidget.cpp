// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#include "SVerseTagDisplayAndEditWidget.h"
 
#include "Containers/VersePath.h"
#include "EditorFontGlyphs.h"
#include "IVerseTagHolder.h"
#include "Misc/ConfigCacheIni.h"
#include "ScopedTransaction.h"
#include "SVerseTagEditWidget.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SVerseTagDisplayAndEditWidget"

namespace SVerseTagDisplayAndEditWidgetLocals
{
	static const TCHAR* ShowFullTagHierarchySection = TEXT("VerseTagsEditor.SVerseTagDisplayAndEditWidget");
	static const TCHAR* ShowFullTagHierarchyKey = TEXT("bShowFullTagHierarchy");

	TSharedRef<SWidget> MakeTagNameBox(const FVerseTagTypeInfo& Tag, TAttribute<FSlateColor> ColorAndOpacity = {})
	{
		return SNew(STextBlock)
			.ColorAndOpacity(ColorAndOpacity)
			.Text(Tag.GetTagDisplayName())
			.ToolTipText(Tag.GetTagVersePath().AsText());
	}
}

namespace UE::VerseTagsEditorUIUtil
{
void SVerseTagDisplayAndEditWidget::Construct(const FArguments& ArgsIn, const TArray<TSharedPtr<IVerseTagHolder>>& TagHoldersIn)
{
	TagHolders = TagHoldersIn;
	bReadOnly = ArgsIn._ReadOnly;
	InitializeAssetReferenceFilterContext = ArgsIn._InitializeAssetReferenceFilterContext;

	GConfig->GetBool(
		SVerseTagDisplayAndEditWidgetLocals::ShowFullTagHierarchySection,
		SVerseTagDisplayAndEditWidgetLocals::ShowFullTagHierarchyKey,
		bShowFullTagHierarchy,
		GEditorPerProjectIni);

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(EditButton, SComboButton)
				.OnGetMenuContent(this, &SVerseTagDisplayAndEditWidget::GetListContent)
				.OnMenuOpenChanged(this, &SVerseTagDisplayAndEditWidget::OnTagListMenuOpenStateChanged)
				.ContentPadding(FMargin(2.0f, 2.0f))
				.MenuPlacement(MenuPlacement_BelowAnchor)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("TagTypeContainerCustomization_Edit", "Edit..."))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SButton)
				.IsEnabled(!bReadOnly)
				.Text(LOCTEXT("TagTypeContainerCustomization_Clear", "Clear All"))
				.OnClicked(this, &SVerseTagDisplayAndEditWidget::OnClearAllButtonClicked)
				.Visibility(this, &SVerseTagDisplayAndEditWidget::GetClearAllVisibility)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SCheckBox)
					.IsChecked(this, &SVerseTagDisplayAndEditWidget::GetShowFullTagHierarchyCheckboxState)
					.OnCheckStateChanged(this, &SVerseTagDisplayAndEditWidget::OnShowFullTagHierarchyCheckboxChanged)
				]
				+ SHorizontalBox::Slot()
				.Padding(FMargin(4.0f))
				.AutoWidth()
				[
					SNew(STextBlock)
					.Justification(ETextJustify::Center)
					.Text(LOCTEXT("ToggleShowFullTagHierarchy_Edit", "Show Tag Hierarchy"))
				]
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SBorder)
			.Padding(4.0f)
			.Visibility(this, &SVerseTagDisplayAndEditWidget::GetTagsListVisibility)
			[
				ActiveTags()
			]
		]
	];
}

void SVerseTagDisplayAndEditWidget::OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags)
{
	RefreshTagList();

	if (TSharedPtr<SVerseTagEditWidget> TagWidget = LastTagWidget.Pin())
	{
		TagWidget->OnNewRootTagsSet(RootTags);
	}
}

TSharedRef<SWidget> SVerseTagDisplayAndEditWidget::GetListContent()
{
	TSharedRef<SVerseTagEditWidget> TagWidget = SNew(SVerseTagEditWidget, TagHolders)
		.ReadOnly(bReadOnly)
		.InitializeAssetReferenceFilterContext(InitializeAssetReferenceFilterContext)
		.OnTagChanged(this, &SVerseTagDisplayAndEditWidget::RefreshTagList);
 
	LastTagWidget = TagWidget;
 
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.MaxHeight(400)
		[
			TagWidget
		];
}
 
void SVerseTagDisplayAndEditWidget::OnTagListMenuOpenStateChanged(bool bIsOpened)
{
	if (bIsOpened)
	{
		TSharedPtr<SVerseTagEditWidget> TagWidget = LastTagWidget.Pin();
		if (TagWidget.IsValid())
		{
			EditButton->SetMenuContentWidgetToFocus(TagWidget->GetWidgetToFocusOnOpen());
		}
	}
}
 
TSharedRef<SWidget> SVerseTagDisplayAndEditWidget::ActiveTags()
{
	RefreshTagList();
 
	SAssignNew(TagListView, SListView<TSharedRef<FVerseTagTypeInfo>>)
		.ListItemsSource(&TagList)
		.SelectionMode(ESelectionMode::None)
		.OnGenerateRow(this, &SVerseTagDisplayAndEditWidget::MakeListViewWidget);
 
	return TagListView->AsShared();
}
 
void SVerseTagDisplayAndEditWidget::RefreshTagList()
{
	TSet<FVerseTagTypeInfo> CurrentTagSet;
	for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (ensure(TagHolder) && TagHolder->IsValid())
		{
			TArray<FVerseTagTypeInfo> Tags;
			ensure(TagHolder->GetValidTagTypeInfos(Tags));
			CurrentTagSet.Append(Tags);
		}
	}
 
	TagList.Empty(CurrentTagSet.Num());
	for (const FVerseTagTypeInfo& CurrentTag : CurrentTagSet)
	{
		TagList.Add(MakeShared<FVerseTagTypeInfo>(CurrentTag));
	}
 
	TagList.Sort([](const TSharedRef<FVerseTagTypeInfo>& A, const TSharedRef<FVerseTagTypeInfo>& B)
	{
		int32 Result = A->GetTagDisplayName().CompareToCaseIgnored(B->GetTagDisplayName());
		if (Result == 0)
		{
			Result = A->GetTagVersePath().Compare(B->GetTagVersePath());
		}
		return Result < 0;
	});
 
	if (TagListView.IsValid())
	{
		TagListView->RequestListRefresh();
	}
}
 
TSharedRef<ITableRow> SVerseTagDisplayAndEditWidget::MakeListViewWidget(TSharedRef<FVerseTagTypeInfo> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	SHorizontalBox::FArguments Args;
	Args
	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(0, 0, 2, 0)
	[
		SNew(SButton)
		.IsEnabled(!bReadOnly)
		.ContentPadding(FMargin(0))
		.ButtonStyle(FAppStyle::Get(), "FlatButton.Danger")
		.ForegroundColor(FSlateColor::UseForeground())
		.OnClicked(this, &SVerseTagDisplayAndEditWidget::OnRemoveTagClicked, *Item)
		[
			SNew(STextBlock)
			.Font(FAppStyle::Get().GetFontStyle("FontAwesome.9"))
			.Text(FEditorFontGlyphs::Times)
		]
	];
 
	if (GetShowFullTagHierarchyCheckboxState() == ECheckBoxState::Checked)
	{
		constexpr FLinearColor HierarchyColor(0.6f, 0.6f, 1.0f, 0.6f);
 
		TArray<FVerseTagTypeInfo> Parents;
		Item->GetParentTagTypes(Parents);
		for (int i = Parents.Num() - 1; i >= 0; --i)
		{
			Args
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SVerseTagDisplayAndEditWidgetLocals::MakeTagNameBox(Parents[i], HierarchyColor)
			];
 
			Args
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.ColorAndOpacity(HierarchyColor)
				.Text(FText::AsCultureInvariant(TEXT(" --> ")))
			];
		}
	}
 
	Args
	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SVerseTagDisplayAndEditWidgetLocals::MakeTagNameBox(*Item)
	];
 
	return SNew( STableRow< TSharedRef<FVerseTagTypeInfo> >, OwnerTable )
	[
		SNew(SBorder)
		.Padding(0.0f)
		.BorderImage(FAppStyle::Get().GetBrush("NoBorder"))
		[
			SArgumentNew(Args, SHorizontalBox)
		]
	];
}
 
 
FReply SVerseTagDisplayAndEditWidget::OnRemoveTagClicked(FVerseTagTypeInfo TagToRemove)
{
	FString NewValue;
 
	FScopedTransaction Transaction(LOCTEXT("TagTypeContainerCustomization_RemoveTag", "Remove Tag"));
 
	for (const TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
	{
		if (ensure(TagHolder.IsValid()) && TagHolder->IsValid())
		{
			// Don't ensure here because we display a union of tags across tag holders, so it
			//  may not be present on all holders.
			TagHolder->RemoveTag(TagToRemove);
		}
	}
 
	RefreshTagList();
	return FReply::Handled();
}
 
ECheckBoxState SVerseTagDisplayAndEditWidget::GetShowFullTagHierarchyCheckboxState() const
{
	return bShowFullTagHierarchy ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}
 
void SVerseTagDisplayAndEditWidget::OnShowFullTagHierarchyCheckboxChanged(ECheckBoxState NewState)
{
	bShowFullTagHierarchy = (NewState == ECheckBoxState::Checked);
	GConfig->SetBool(
		SVerseTagDisplayAndEditWidgetLocals::ShowFullTagHierarchySection,
		SVerseTagDisplayAndEditWidgetLocals::ShowFullTagHierarchyKey,
		bShowFullTagHierarchy,
		GEditorPerProjectIni);
	RefreshTagList();
}
 
FReply SVerseTagDisplayAndEditWidget::OnClearAllButtonClicked()
{
	{
		FScopedTransaction Transaction(LOCTEXT("TagTypeContainerCustomization_RemoveAllTags", "Remove All  Tags"));
 
		for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
		{
			if (ensure(TagHolder) && TagHolder->IsValid())
			{
				// Don't ensure here because we display a union of tags across tag holders, and
				//  some may not have tags to clear.
				TagHolder->ClearTags();
			}
		}
	}
 
	RefreshTagList();
	return FReply::Handled();
}
 
EVisibility SVerseTagDisplayAndEditWidget::GetClearAllVisibility() const
{
	return TagList.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}
 
EVisibility SVerseTagDisplayAndEditWidget::GetTagsListVisibility() const
{
	return TagList.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}
}//end namespace UE::VerseTagsEditorUIUtil

#undef LOCTEXT_NAMESPACE
