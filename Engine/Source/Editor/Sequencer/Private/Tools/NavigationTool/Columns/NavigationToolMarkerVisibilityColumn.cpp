// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolMarkerVisibilityColumn.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolMarkerVisibility.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NavigationToolMarkerVisibilityColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolMarkerVisibilityColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("NavigationToolMarkerVisibilityColumn", "Marker Visibility");
}

const FSlateBrush* FNavigationToolMarkerVisibilityColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("AnimTimeline.SectionMarker"));
}

SHeaderRow::FColumn::FArguments FNavigationToolMarkerVisibilityColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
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
			.Image(FAppStyle::GetBrush(TEXT("AnimTimeline.SectionMarker")))
		];
}

TSharedRef<SWidget> FNavigationToolMarkerVisibilityColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	if (!InItem->IsA<IMarkerVisibilityExtension>())
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SNavigationToolMarkerVisibility, SharedThis(this), InItem, InToolView, InRow);
}

}

#undef LOCTEXT_NAMESPACE
