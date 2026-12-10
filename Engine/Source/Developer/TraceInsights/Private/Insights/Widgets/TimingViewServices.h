// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// TraceInsightsCore
#include "InsightsCore/Timing/Widgets/SBaseTimingView.h"

class FTimingTrackViewport;

namespace UE::Insights::TimingProfiler
{

// The settings, Go To Time settings and auto-scroll frame alignment of the Unreal Insights timing views. Each function
// has the signature of the SBaseTimingView delegate type named in its comment, so that a host can bind it to the
// matching SBaseTimingView event.

/** Fills OutSettings from the Insights settings ([Insights.TimingProfiler]). See SBaseTimingView::FOnLoadSettings. */
void LoadTimingViewSettings(SBaseTimingView::FSettings& OutSettings);

/**
 * Sets the member of Settings named by Setting in the Insights settings ([Insights.TimingProfiler]) and saves the
 * Insights settings, only if its value differs from the stored one. See SBaseTimingView::FOnSaveSetting.
 */
void SaveTimingViewSetting(SBaseTimingView::ESetting Setting, const SBaseTimingView::FSettings& Settings);

/**
 * Gets the start time of the viewport for one auto-scroll update, aligned with the frames of type FrameAlignment
 * (ETraceFrameType) of the session of FInsightsManager. Returns DefaultStartTime if FrameAlignment is negative, or if
 * there is no session or no frame of that type. See SBaseTimingView::FOnAlignAutoScrollStartTime.
 */
double AlignAutoScrollStartTimeToFrame(const FTimingTrackViewport& Viewport, int32 FrameAlignment, double ViewportOffsetPercent, double DefaultStartTime);

/** Fills OutSettings from the Insights settings ([Insights.GoToTime]). See SBaseTimingView::FOnLoadGoToTimeSettings. */
void LoadTimingViewGoToTimeSettings(SBaseTimingView::FGoToTimeSettings& OutSettings);

/**
 * Sets every member of Settings in the Insights settings ([Insights.GoToTime]) and saves the Insights settings.
 * See SBaseTimingView::FOnSaveGoToTimeSettings.
 */
void SaveTimingViewGoToTimeSettings(const SBaseTimingView::FGoToTimeSettings& Settings);

} // namespace UE::Insights::TimingProfiler
