// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolLabelItem.h"
#include "ActorEditorUtils.h"
#include "Tools/NavigationTool/NavigationToolSettings.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolExpanderArrow.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"

#define LOCTEXT_NAMESPACE "SNavigationToolLabelItem"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolLabelItem::Construct(const FArguments& InArgs
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakItem = InItem;
	WeakView = InRowWidget->GetToolView();

	const auto ItemRef = InItem.ToSharedRef();

	InItem->OnRenameAction().AddSP(this, &SNavigationToolLabelItem::OnRenameAction);

	ChildSlot
	[
		SNew(SBox)
		.MinDesiredHeight(25)
		.Padding(3.f, 0.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SNavigationToolExpanderArrow, InRowWidget)
				.ExpanderArrowArgs(SExpanderArrow::FArguments()
				.IndentAmount(12)
				.ShouldDrawWires(true))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(2.f, 0.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 1.f, 6.f, 1.f))
				[
					SNew(SBox)
					.WidthOverride(16.f)
					.HeightOverride(16.f)
					[
						SNew(SImage)
						.IsEnabled(this, &SNavigationToolLabelItem::IsItemEnabled)
						.Image(ItemRef, &INavigationToolItem::GetIconBrush)
						.ToolTipText(ItemRef, &INavigationToolItem::GetIconTooltipText)
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f)
				[
					SAssignNew(InlineTextBlock, SInlineEditableTextBlock)
					.IsEnabled(this, &SNavigationToolLabelItem::IsItemEnabled)
					.Text(this, &SNavigationToolLabelItem::GetItemText)
					.Style(GetTextBlockStyle())
					.HighlightText(InRowWidget->GetHighlightText())
					.ColorAndOpacity(this, &SNavigationToolLabelItem::GetForegroundColor)
					.OnTextCommitted(this, &SNavigationToolLabelItem::OnLabelTextCommitted)
					.OnVerifyTextChanged(this, &SNavigationToolLabelItem::OnVerifyItemLabelChanged)
					.OnEnterEditingMode(this, &SNavigationToolLabelItem::OnEnterEditingMode)
					.OnExitEditingMode(this, &SNavigationToolLabelItem::OnExitEditingMode)
					.IsSelected(FIsSelected::CreateSP(InRowWidget, &SNavigationToolTreeRow::IsSelectedExclusively))
					.IsReadOnly(this, &SNavigationToolLabelItem::IsReadOnly)
				]
			]
		]
	];
}

bool SNavigationToolLabelItem::IsReadOnly() const
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return true;
	}

	if (const IRenameableExtension* const RenameableExtension = Item->CastTo<IRenameableExtension>())
	{
		if (!RenameableExtension->CanRename())
		{
			return true;
		}
	}

	const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin();
	if (!ToolView.IsValid())
	{
		return true;
	}

	return ToolView->IsItemReadOnly(Item);
}

bool SNavigationToolLabelItem::IsItemEnabled() const
{
	if (WeakItem.IsValid() && WeakView.IsValid())
	{
		return !WeakView.Pin()->IsItemReadOnly(WeakItem.Pin());
	}
	return false;
}

FText SNavigationToolLabelItem::GetItemText() const
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return FText::GetEmpty();
	}

	if (bInEditingMode)
	{
		return Item->GetDisplayName();
	}

	const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin();
	if (!ToolView.IsValid())
	{
		return FText::GetEmpty();
	}

	if (FNavigationToolSequence* const SequenceItem = Item->CastTo<FNavigationToolSequence>())
	{
		const TSharedRef<FNavigationToolSequence> SequenceItemRef = StaticCastSharedRef<FNavigationToolSequence>(SequenceItem->AsShared());
		const UNavigationToolSettings* const ToolSettings = GetDefault<UNavigationToolSettings>();
		return SequenceDisplayNameWithModifyAndInactiveStatus(SequenceItemRef, ToolSettings->ShouldUseShortNames(), true);
	}

	return Item->GetDisplayName();
}

bool SNavigationToolLabelItem::OnVerifyItemLabelChanged(const FText& InLabel, FText& OutErrorMessage)
{
	return FActorEditorUtils::ValidateActorName(InLabel, OutErrorMessage);
}

void SNavigationToolLabelItem::OnLabelTextCommitted(const FText& InLabel, ETextCommit::Type InCommitInfo)
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return;
	}

	switch (InCommitInfo)
	{
		case ETextCommit::OnEnter:
		case ETextCommit::OnUserMovedFocus:
			RenameItem(InLabel);
			Item->OnRenameAction().Broadcast(ENavigationToolRenameAction::Completed, WeakView.Pin());
			break;

		case ETextCommit::Default:
		case ETextCommit::OnCleared:
		default:
			Item->OnRenameAction().Broadcast(ENavigationToolRenameAction::Cancelled, WeakView.Pin());
			break;
	}
}

void SNavigationToolLabelItem::RenameItem(const FText& InLabel)
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return;
	}

	IRenameableExtension* const RenameableExtension = Item->CastTo<IRenameableExtension>();
	if (!RenameableExtension)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("ItemRename", "Rename Item"));

	const bool bRenameSuccessful = RenameableExtension->Rename(InLabel.ToString());
	if (bRenameSuccessful && WeakView.IsValid())
	{
		WeakView.Pin()->SetKeyboardFocus();
	}
}

void SNavigationToolLabelItem::OnRenameAction(ENavigationToolRenameAction InRenameAction, const TSharedPtr<INavigationToolView>& InToolView) const
{
	if (InRenameAction == ENavigationToolRenameAction::Requested && InToolView == WeakView)
	{
		InlineTextBlock->EnterEditingMode();
	}
}

void SNavigationToolLabelItem::OnEnterEditingMode()
{
	bInEditingMode = true;
}

void SNavigationToolLabelItem::OnExitEditingMode()
{
	bInEditingMode = false;
}

const FInlineEditableTextBlockStyle* SNavigationToolLabelItem::GetTextBlockStyle() const
{
	return &FCoreStyle::Get().GetWidgetStyle<FInlineEditableTextBlockStyle>(TEXT("InlineEditableTextBlockStyle"));
}

}

#undef LOCTEXT_NAMESPACE
