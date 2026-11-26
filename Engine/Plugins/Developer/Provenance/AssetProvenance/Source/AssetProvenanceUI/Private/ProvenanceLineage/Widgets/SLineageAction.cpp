// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/Widgets/SLineageAction.h"

#include "ProvenanceLineage/ViewModels/LineageActionItem.h"
#include "ProvenanceLineage/Widgets/Utils/SRelativeTime.h"
#include "ProvenanceStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::AssetProvenanceUI::SLineageActionDetail
{
/** Fixed width, so the summaries of all actions start at the same position. */
static TSharedRef<SWidget> MakeNumberBadge(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction)
{
	return SNew(SBox)
		.WidthOverride(InStyle.GetFloat("ProvenanceLineage.Action.NumberWidth"))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		[
			SNew(SBorder)
			.BorderImage(InStyle.GetBrush("ProvenanceLineage.Action.NumberBadge"))
			.Padding(InStyle.GetMargin("ProvenanceLineage.Action.NumberBadgePadding"))
			.ToolTipText(InAction.NumberTooltip)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(InAction.Number))
				.Font(InStyle.GetFontStyle("ProvenanceLineage.Action.NumberFont"))
			]
		];
}

/** Fixed width, so the details of all actions start at the same position. */
static TSharedRef<SWidget> MakeSummary(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction)
{
	return SNew(SBox)
		.WidthOverride(InStyle.GetFloat("ProvenanceLineage.Action.SummaryWidth"))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.ActionName)
				.ToolTipText(InAction.ActionTooltip)
				.Font(InStyle.GetFontStyle("ProvenanceLineage.Action.TitleFont"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.SourceType)
				.ToolTipText(InAction.SourceTypeTooltip)
				.ColorAndOpacity(InStyle.GetSlateColor("SubduedText.Color"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility(InAction.SourceType.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InAction.ModelName)
				.ToolTipText(InAction.ModelTooltip)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility(InAction.ModelName.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			]
		];
}

/** Fixed width, so the details of all actions end at the same position. */
static TSharedRef<SWidget> MakeTime(const FProvenanceStyle& InStyle, const FLineageActionItem& InAction)
{
	return SNew(SBox)
		.WidthOverride(InStyle.GetFloat("ProvenanceLineage.TimeWidth"))
		.HAlign(HAlign_Left)
		[
			SNew(SRelativeTime)
			.TimeUtc(InAction.TimeUtc)
		];
}
}

namespace UE::AssetProvenanceUI
{
void SLineageAction::Construct(const FArguments& InArgs, const FLineageActionItem& InAction)
{
	using namespace SLineageActionDetail;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const FMargin ColumnPadding = Style.GetMargin("ProvenanceLineage.Action.ColumnPadding");

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("ProvenanceLineage.Action.Border"))
		.Padding(Style.GetMargin("ProvenanceLineage.Action.BorderPadding"))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(ColumnPadding)
			[
				MakeNumberBadge(Style, InAction)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(ColumnPadding)
			[
				MakeSummary(Style, InAction)
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(InAction.Detail)
				.ToolTipText(InAction.DetailTooltip)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Top)
			.Padding(Style.GetMargin("ProvenanceLineage.Action.TimePadding"))
			[
				MakeTime(Style, InAction)
			]
		]
	];
}
}
