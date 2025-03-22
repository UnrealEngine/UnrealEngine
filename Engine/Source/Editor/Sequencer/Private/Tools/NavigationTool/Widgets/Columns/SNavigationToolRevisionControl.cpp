// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolRevisionControl.h"
#include "Styling/StyleColors.h"
#include "Tools/NavigationTool/Columns/NavigationToolRevisionControlColumn.h"
#include "Tools/NavigationTool/Extensions/IRevisionControlExtension.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"

#define LOCTEXT_NAMESPACE "SNavigationToolRevisionControl"

namespace UE::Sequencer::NavigationTool
{

EItemRevisionControlState GetRevisionControlState(const FNavigationToolItemPtr& InItem)
{
	if (const IRevisionControlExtension* const RevisionControlExt = InItem->CastTo<IRevisionControlExtension>())
	{
		return RevisionControlExt->GetRevisionControlState();
	}
	return EItemRevisionControlState::None;
}

void SetIsRevisionControlled(const FNavigationToolItemPtr& InItem, const bool bInIsRevisionControlled)
{
	if (IRevisionControlExtension* const RevisionControlExt = InItem->CastTo<IRevisionControlExtension>())
	{
		const bool bItemRevisionControlled = RevisionControlExt->GetRevisionControlState() == EItemRevisionControlState::CheckedOut;
		if (bItemRevisionControlled != bInIsRevisionControlled)
		{
			RevisionControlExt->SetIsRevisionControlled(bInIsRevisionControlled);
		}
	}
}

void SNavigationToolRevisionControl::Construct(const FArguments& InArgs
	, const TSharedRef<FNavigationToolRevisionControlColumn>& InColumn
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakColumn = InColumn;
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	SetToolTipText(TAttribute<FText>::CreateSP(this, &SNavigationToolRevisionControl::GetToolTipText));

	SImage::Construct(SImage::FArguments()
		.Image(this, &SNavigationToolRevisionControl::GetBrush)
		.ColorAndOpacity(this, &SNavigationToolRevisionControl::GetForegroundColor));
}

FSlateColor SNavigationToolRevisionControl::GetForegroundColor() const
{
	const IRevisionControlExtension* const RevisionControlExt = WeakItem.Pin()->CastTo<IRevisionControlExtension>();
	if (!RevisionControlExt)
	{
		return FStyleColors::Transparent;
	}

	switch (GetRevisionControlState())
	{
	case EItemRevisionControlState::None:
		return FStyleColors::Transparent;
	case EItemRevisionControlState::PartiallyCheckedOut:
		return FStyleColors::White25;
	case EItemRevisionControlState::CheckedOut:
		return FStyleColors::Foreground;
	}

	return FStyleColors::Transparent;
}

const FSlateBrush* SNavigationToolRevisionControl::GetBrush() const
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return nullptr;
	}

	const IRevisionControlExtension* const RevisionControlExt = Item->CastTo<IRevisionControlExtension>();
	if (!RevisionControlExt)
	{
		return nullptr;
	}

	return RevisionControlExt->GetRevisionControlStatusIcon();
}

FText SNavigationToolRevisionControl::GetToolTipText() const
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return FText::GetEmpty();
	}

	const IRevisionControlExtension* const RevisionControlExt = Item->CastTo<IRevisionControlExtension>();
	if (!RevisionControlExt)
	{
		return FText::GetEmpty();
	}

	return RevisionControlExt->GetRevisionControlStatusText();
}

EItemRevisionControlState SNavigationToolRevisionControl::GetRevisionControlState() const
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return EItemRevisionControlState::None;
	}

	const IRevisionControlExtension* const RevisionControlExt = Item->CastTo<IRevisionControlExtension>();
	if (!RevisionControlExt)
	{
		return EItemRevisionControlState::None;
	}

	return RevisionControlExt->GetRevisionControlState();
}

void SNavigationToolRevisionControl::SetIsRevisionControlled(const bool bInRevisionControlled)
{
	const FNavigationToolItemPtr Item = WeakItem.Pin();
	if (!Item.IsValid())
	{
		return;
	}

	const IRevisionControlExtension* const RevisionControlExt = Item->CastTo<IRevisionControlExtension>();
	if (!RevisionControlExt)
	{
		return;
	}

	const bool bIsRevisionControlled = RevisionControlExt->GetRevisionControlState() == EItemRevisionControlState::CheckedOut;
	if (bIsRevisionControlled == bInRevisionControlled)
	{
		return;
	}

	OnSetIsRevisionControlled(Item, bInRevisionControlled);

	if (const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin())
	{
		ToolView->RequestRefresh();
	}
}

void SNavigationToolRevisionControl::OnSetIsRevisionControlled(const FNavigationToolItemPtr& InItem, const bool bInIsRevisionControlled)
{
	if (IRevisionControlExtension* const RevisionControlExt = InItem->CastTo<IRevisionControlExtension>())
	{
		RevisionControlExt->SetIsRevisionControlled(bInIsRevisionControlled);
	}

	// Apply the same visibility to the children
	for (const FNavigationToolItemPtr& Child : InItem->GetChildren())
	{
		if (IRevisionControlExtension* const RevisionControlExt = Child->CastTo<IRevisionControlExtension>())
		{
			RevisionControlExt->SetIsRevisionControlled(bInIsRevisionControlled);
		}
	}
}

}

#undef LOCTEXT_NAMESPACE
