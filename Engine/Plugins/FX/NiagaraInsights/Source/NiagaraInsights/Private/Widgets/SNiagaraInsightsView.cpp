// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraInsightsView.h"

#include "SNiagaraRangeStatsView.h"
#include "SNiagaraSoloView.h"

#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SNiagaraInsightsView"

namespace UE::NiagaraInsights
{

void SNiagaraInsightsView::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 4.f, 4.f, 4.f)
		[
			MakePageSelector()
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(PageSwitcher, SWidgetSwitcher)
			.WidgetIndex(int32(ActivePage))

			+ SWidgetSwitcher::Slot()
			[
				SNew(SNiagaraRangeStatsView)
			]

			+ SWidgetSwitcher::Slot()
			[
				SNew(SNiagaraSoloView)
			]
		]
	];
}

TSharedRef<SWidget> SNiagaraInsightsView::MakePageSelector()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SSegmentedControl<ENiagaraInsightsPage>)
			.Value(this, &SNiagaraInsightsView::GetActivePage)
			.OnValueChanged(this, &SNiagaraInsightsView::SetActivePage)

			+ SSegmentedControl<ENiagaraInsightsPage>::Slot(ENiagaraInsightsPage::Stats)
				.Text(LOCTEXT("Page_Stats", "Stats"))
				.ToolTip(LOCTEXT("Page_StatsTooltip", "Top-5 Niagara systems by cost and instance count for the selected time range."))

			+ SSegmentedControl<ENiagaraInsightsPage>::Slot(ENiagaraInsightsPage::Solo)
				.Text(LOCTEXT("Page_Solo", "Solo"))
				.ToolTip(LOCTEXT("Page_SoloTooltip", "Niagara system assets that needed solo mode in the selected time range, most likely stuck first."))
		];
}

void SNiagaraInsightsView::SetActivePage(ENiagaraInsightsPage InPage)
{
	ActivePage = InPage;
	if (PageSwitcher.IsValid())
	{
		PageSwitcher->SetActiveWidgetIndex(int32(InPage));
	}
}

} // namespace UE::NiagaraInsights

#undef LOCTEXT_NAMESPACE
