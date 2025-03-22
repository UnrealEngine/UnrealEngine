// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolTakeColumn.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolTake.h"

#define LOCTEXT_NAMESPACE "NavigationToolTakesColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolTakeColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("TakesColumn", "Takes");
}

const FSlateBrush* FNavigationToolTakeColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("ClassIcon.LevelSequence"));
}

SHeaderRow::FColumn::FArguments FNavigationToolTakeColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
	, const float InFillSize)
{
	const FName ColumnId = GetColumnId();

	return SHeaderRow::Column(ColumnId)
		.FillWidth(InFillSize)
		.HAlignHeader(HAlign_Center)
		.VAlignHeader(VAlign_Center)
		.HAlignCell(HAlign_Fill)
		.VAlignCell(VAlign_Center)
		.DefaultLabel(GetColumnDisplayNameText())
		.OnGetMenuContent(InToolView, &INavigationToolView::GetColumnMenuContent, ColumnId);
}

TSharedRef<SWidget> FNavigationToolTakeColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	if (!InItem->IsA<FNavigationToolSequence>())
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SNavigationToolTake, InItem, InToolView, InRow);
}

}

#undef LOCTEXT_NAMESPACE
