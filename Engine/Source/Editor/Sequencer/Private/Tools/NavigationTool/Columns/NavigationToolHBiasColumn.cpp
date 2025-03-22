// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolHBiasColumn.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolHBias.h"

#define LOCTEXT_NAMESPACE "NavigationToolHBiasColumn"

namespace UE::Sequencer::NavigationTool
{
	
FText FNavigationToolHBiasColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("HBiasColumn", "HBias");
}

const FSlateBrush* FNavigationToolHBiasColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("ClassIcon.TimelineComponent"));
}

SHeaderRow::FColumn::FArguments FNavigationToolHBiasColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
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

TSharedRef<SWidget> FNavigationToolHBiasColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	if (!InItem->IsA<FNavigationToolSequence>())
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SNavigationToolHBias, InItem, InToolView, InRow);
}

}

#undef LOCTEXT_NAMESPACE
