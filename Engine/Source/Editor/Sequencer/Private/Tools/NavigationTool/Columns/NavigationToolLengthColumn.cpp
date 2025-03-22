// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolLengthColumn.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolLength.h"

#define LOCTEXT_NAMESPACE "NavigationToolLengthColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolLengthColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("LengthColumn", "Length");
}

const FSlateBrush* FNavigationToolLengthColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("CurveEd.FitHorizontal"));
}

SHeaderRow::FColumn::FArguments FNavigationToolLengthColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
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

TSharedRef<SWidget> FNavigationToolLengthColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	return SNew(SNavigationToolLength, InItem, InToolView, InRow);
}

}

#undef LOCTEXT_NAMESPACE
