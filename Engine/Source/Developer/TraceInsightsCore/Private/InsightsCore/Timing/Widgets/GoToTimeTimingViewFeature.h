// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

// TraceInsightsCore
#include "InsightsCore/Timing/Widgets/ITimingViewFeature.h"
#include "InsightsCore/Timing/Widgets/SBaseTimingView.h"

class FMenuBuilder;

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The Go To Time feature of a timing view: the Go to Time command (FBaseTimingViewCommands::GoToTime), its context menu
 * entry after Quick Find, with the extension hook "GoToTime", and its dialog, which navigates the view to a time.
 */
class FGoToTimeTimingViewFeature final : public ITimingViewFeature, public TSharedFromThis<FGoToTimeTimingViewFeature>
{
public:
	/**
	 * @param InOnLoadSettings Fills the options the dialog opens with; called each time the dialog opens.
	 * @param InOnSaveSettings Saves the options of the dialog; called on each navigation.
	 */
	FGoToTimeTimingViewFeature(SBaseTimingView::FOnLoadGoToTimeSettings InOnLoadSettings, SBaseTimingView::FOnSaveGoToTimeSettings InOnSaveSettings);

	//~ Begin ITimingViewFeature interface
	virtual void BindCommands(const TSharedRef<SBaseTimingView>& InView, FUICommandList& InCommandList) override;
	virtual void ExtendContextMenu(const TSharedRef<SBaseTimingView>& InView, TSharedRef<FExtender> InExtender) override;
	//~ End ITimingViewFeature interface

private:
	void AddMenuEntry(FMenuBuilder& MenuBuilder);
	void GoToTime_Execute(TWeakPtr<SBaseTimingView> InWeakView);

	SBaseTimingView::FOnLoadGoToTimeSettings OnLoadSettings;
	SBaseTimingView::FOnSaveGoToTimeSettings OnSaveSettings;
};

} // namespace UE::Insights
