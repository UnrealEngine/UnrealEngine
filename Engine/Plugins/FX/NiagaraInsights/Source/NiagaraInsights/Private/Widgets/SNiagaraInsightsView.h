// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

class SWidgetSwitcher;

namespace UE::NiagaraInsights
{

/** The pages hosted by SNiagaraInsightsView, in the order they appear in the page selector. */
enum class ENiagaraInsightsPage : int32
{
	Stats,
	Solo,
};

/**
 * Container for the Niagara Insights tab, holding one page per analysis of the selected time range. Pages are all
 * constructed up front and stay bound to the timing session, so none can be showing results from an older range.
 */
class SNiagaraInsightsView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraInsightsView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> MakePageSelector();

	ENiagaraInsightsPage GetActivePage() const { return ActivePage; }
	void SetActivePage(ENiagaraInsightsPage InPage);

	TSharedPtr<SWidgetSwitcher> PageSwitcher;
	ENiagaraInsightsPage ActivePage = ENiagaraInsightsPage::Stats;
};

} // namespace UE::NiagaraInsights
