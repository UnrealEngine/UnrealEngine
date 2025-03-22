// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolItemsColumn.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolItemList.h"

#define LOCTEXT_NAMESPACE "NavigationToolItemsColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolItemsColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("DisplayName", "Items");
}

const FSlateBrush* FNavigationToolItemsColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("ClassIcon.AbilitySystemComponent"));
}

SHeaderRow::FColumn::FArguments FNavigationToolItemsColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
	, const float InFillSize)
{
	const FName ColumnId = GetColumnId();

	return SHeaderRow::Column(ColumnId)
		.FillWidth(InFillSize)
		.HAlignHeader(HAlign_Left)
		.VAlignHeader(VAlign_Center)
		.HAlignCell(HAlign_Fill)
		.VAlignCell(VAlign_Center)
		.DefaultLabel(GetColumnDisplayNameText())
		.OnGetMenuContent(InToolView, &INavigationToolView::GetColumnMenuContent, ColumnId);
}

TSharedRef<SWidget> FNavigationToolItemsColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	return SNew(SNavigationToolItemList, InItem, InToolView, InRow);
}

}

#undef LOCTEXT_NAMESPACE
