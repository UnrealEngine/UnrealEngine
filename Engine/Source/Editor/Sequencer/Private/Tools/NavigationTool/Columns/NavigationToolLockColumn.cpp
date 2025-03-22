// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolLockColumn.h"
#include "Styling/StyleColors.h"
#include "Tools/NavigationTool/Extensions/ISequenceLockableExtension.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolLock.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "NavigationToolLockColumn"

namespace UE::Sequencer::NavigationTool
{

FText FNavigationToolLockColumn::GetColumnDisplayNameText() const
{
	return LOCTEXT("LockColumn", "Lock");
}

const FSlateBrush* FNavigationToolLockColumn::GetIconBrush() const
{
	return FAppStyle::GetBrush(TEXT("Icons.Lock"));
}

SHeaderRow::FColumn::FArguments FNavigationToolLockColumn::ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView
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
			.ColorAndOpacity(FStyleColors::Foreground)
			.Image(FAppStyle::GetBrush(TEXT("Icons.Lock")))
		];
}

TSharedRef<SWidget> FNavigationToolLockColumn::ConstructRowWidget(const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InToolView
	, const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	if (!InItem->IsA<ISequenceLockableExtension>())
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SNavigationToolLock, InItem, InToolView, InRow)
		];
}

}

#undef LOCTEXT_NAMESPACE
