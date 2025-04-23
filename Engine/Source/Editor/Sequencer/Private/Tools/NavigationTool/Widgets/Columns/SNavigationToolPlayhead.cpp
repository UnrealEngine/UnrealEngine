// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolPlayhead.h"
#include "Editor.h"
#include "Styling/StyleColors.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Columns/NavigationToolPlayheadColumn.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"

#define LOCTEXT_NAMESPACE "SNavigationToolPlayhead"

namespace UE::Sequencer::NavigationTool
{

EItemContainsPlayhead GetItemContainsPlayhead(const FNavigationToolItemPtr& InItem)
{
	if (!InItem.IsValid())
	{
		return EItemContainsPlayhead::None;
	}

	IPlayheadExtension* const PlayheadItem = InItem->CastTo<IPlayheadExtension>();
	if (!PlayheadItem)
	{
		return EItemContainsPlayhead::None;
	}

	return PlayheadItem->ContainsPlayhead();
}

void SNavigationToolPlayhead::Construct(const FArguments& InArgs
	, const TSharedRef<FNavigationToolPlayheadColumn>& InColumn
	, const FNavigationToolItemRef& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakColumn = InColumn;
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	SImage::Construct(SImage::FArguments()
		.IsEnabled(this, &SNavigationToolPlayhead::IsVisibilityWidgetEnabled)
		.ColorAndOpacity(this, &SNavigationToolPlayhead::GetForegroundColor)
		.Image(this, &SNavigationToolPlayhead::GetBrush));
}

const FSlateBrush* SNavigationToolPlayhead::GetBrush() const
{
	return FAppStyle::GetBrush(TEXT("GenericPlay"));
}

FSlateColor SNavigationToolPlayhead::GetForegroundColor() const
{
	const bool bIsItemHovered = WeakRowWidget.IsValid() && WeakRowWidget.Pin()->IsHovered();

	if (IsHovered() || bIsItemHovered)
	{
		switch (GetContainsPlayhead())
		{
		case EItemContainsPlayhead::None:
			return FStyleColors::White25;

		case EItemContainsPlayhead::PartiallyContainsPlayhead:
			return FStyleColors::ForegroundHover.GetSpecifiedColor() * FStyleColors::AccentGreen.GetSpecifiedColor();

		case EItemContainsPlayhead::ContainsPlayhead:
			return FStyleColors::ForegroundHover.GetSpecifiedColor() * FStyleColors::AccentGreen.GetSpecifiedColor();
		}
	}
	else
	{
		switch (GetContainsPlayhead())
		{
		case EItemContainsPlayhead::None:
			return FStyleColors::Transparent;

		case EItemContainsPlayhead::PartiallyContainsPlayhead:
			return FStyleColors::White25.GetSpecifiedColor() * FStyleColors::AccentGreen.GetSpecifiedColor();

		case EItemContainsPlayhead::ContainsPlayhead:
			return FStyleColors::Foreground.GetSpecifiedColor() * FStyleColors::AccentGreen.GetSpecifiedColor();
		}
	}

	return FStyleColors::Transparent;
}

EItemContainsPlayhead SNavigationToolPlayhead::GetContainsPlayhead() const
{
	return GetItemContainsPlayhead(WeakItem.Pin());
}

}

#undef LOCTEXT_NAMESPACE
