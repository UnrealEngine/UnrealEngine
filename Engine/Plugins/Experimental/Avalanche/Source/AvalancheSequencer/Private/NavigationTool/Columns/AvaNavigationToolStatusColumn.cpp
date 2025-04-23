// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaNavigationToolStatusColumn.h"
#include "ISequencer.h"
#include "NavigationTool/NavigationToolAvaSequence.h"
#include "NavigationTool/Columns/SAvaNavigationToolStatus.h"
#include "Styling/AppStyle.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/INavigationToolView.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

#define LOCTEXT_NAMESPACE "AvaNavigationToolStatusColumn"

namespace UE::Sequencer::NavigationTool
{

FText FAvaNavigationToolStatusColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("StatusColumn", "Status");
}

const FSlateBrush* FAvaNavigationToolStatusColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("FoliageEditMode.BubbleBorder"));
}

SHeaderRow::FColumn::FArguments FAvaNavigationToolStatusColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView, const float InFillSize)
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

TSharedRef<SWidget> FAvaNavigationToolStatusColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	if (!InItem->IsA<FNavigationToolAvaSequence>())
	{
		return SNullWidget::NullWidget;
	}

	const TSharedPtr<INavigationTool> OwnerTool = InToolView->GetOwnerTool();
	if (!OwnerTool.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	const TSharedPtr<ISequencer> Sequencer = OwnerTool->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SAvaNavigationToolStatus, InItem, InToolView, InRow, Sequencer.ToSharedRef());
}

} // UE::Sequencer::NavigationTool

#undef LOCTEXT_NAMESPACE
