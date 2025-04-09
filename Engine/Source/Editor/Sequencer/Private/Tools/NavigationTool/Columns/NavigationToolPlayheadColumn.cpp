// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolPlayheadColumn.h"
#include "Tools/NavigationTool/INavigationToolView.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolPlayhead.h"
#include "Widgets/Views/SHeaderRow.h"

#define LOCTEXT_NAMESPACE "NavigationToolPlayheadColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolPlayheadColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("NavigationToolPlayheadColumn", "Playhead");
}

const FSlateBrush* FNavigationToolPlayheadColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("GenericPlay"));
}

SHeaderRow::FColumn::FArguments FNavigationToolPlayheadColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
	, const float InFillSize)
{
	const FName ColumnId = GetColumnId();

	return SHeaderRow::Column(ColumnId)
		.FixedWidth(24.f)
		.HAlignHeader(HAlign_Center)
		.VAlignHeader(VAlign_Center)
		.HAlignCell(HAlign_Center)
		.VAlignCell(VAlign_Center)
		.DefaultLabel(GetColumnDisplayNameText())
		.DefaultTooltip(GetColumnDisplayNameText())
		[
			SNew(SImage)
			.ColorAndOpacity(FSlateColor::UseForeground())
			.Image(FAppStyle::GetBrush(TEXT("GenericPlay")))
		];
}

TSharedRef<SWidget> FNavigationToolPlayheadColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	if (!InItem->IsA<IPlayheadExtension>())
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SNavigationToolPlayhead, SharedThis(this), InItem, InToolView, InRow);
}

}

#undef LOCTEXT_NAMESPACE
