// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolLabelColumn.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/NavigationToolView.h"

#define LOCTEXT_NAMESPACE "NavigationToolLabelColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolLabelColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("LabelColumn", "Label");
}

const FSlateBrush* FNavigationToolLabelColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("ClassIcon.FontFace"));
}

SHeaderRow::FColumn::FArguments FNavigationToolLabelColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
	, const float InFillSize)
{
	const FName ColumnId = GetColumnId();

	return SHeaderRow::Column(ColumnId)
		.FillWidth(InFillSize)
		.DefaultLabel(GetColumnDisplayNameText())
		.ShouldGenerateWidget(true)
		.OnGetMenuContent(InToolView, &INavigationToolView::GetColumnMenuContent, ColumnId);
}

TSharedRef<SWidget> FNavigationToolLabelColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	return InItem->GenerateLabelWidget(InRow);
}

}

#undef LOCTEXT_NAMESPACE
