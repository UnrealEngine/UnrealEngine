// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Templates/SharedPointer.h"

// TraceInsightsCore
#include "InsightsCore/Timing/Widgets/ITimingViewFeature.h"

#define UE_API TRACEINSIGHTS_API

class FMenuBuilder;

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The Go To Frame feature of a timing view: the Go to Frame command (Ctrl+G by default), its context menu entry before
 * Go To Time, with the extension hook "GoToFrame", and its dialog, which navigates the view to a game or rendering
 * frame by number. The dialog reads the frames of the view's analysis session (SBaseTimingView::GetAnalysisSession).
 * Its options are saved in [Insights.GoToFrame] of the Unreal Insights settings, on each navigation.
 * Add it to a view with SBaseTimingView::AddFeature.
 */
class FGoToFrameTimingViewFeature final : public ITimingViewFeature, public TSharedFromThis<FGoToFrameTimingViewFeature>
{
public:
	/**
	 * Called when the dialog navigates to a frame, before the view zooms on it or selects it. Makes the track that
	 * shows the frames of FrameType visible.
	 */
	DECLARE_DELEGATE_OneParam(FOnShowFrameTrack, ETraceFrameType /*FrameType*/);

	/** @param InOnShowFrameTrack Optional. Shows the frame track of the view when the dialog navigates to a frame. */
	UE_API explicit FGoToFrameTimingViewFeature(FOnShowFrameTrack InOnShowFrameTrack = FOnShowFrameTrack());

	//~ Begin ITimingViewFeature interface
	UE_API virtual void BindCommands(const TSharedRef<SBaseTimingView>& InView, FUICommandList& InCommandList) override;
	UE_API virtual void ExtendContextMenu(const TSharedRef<SBaseTimingView>& InView, TSharedRef<FExtender> InExtender) override;
	//~ End ITimingViewFeature interface

private:
	void AddMenuEntry(FMenuBuilder& MenuBuilder);
	void GoToFrame_Execute(TWeakPtr<SBaseTimingView> InWeakView);

	FOnShowFrameTrack OnShowFrameTrack;
};

} // namespace UE::Insights::TimingProfiler

#undef UE_API
