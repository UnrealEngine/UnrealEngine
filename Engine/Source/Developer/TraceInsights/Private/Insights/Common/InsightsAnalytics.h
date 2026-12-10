// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Misc/Optional.h"

namespace UE::Insights
{

/**
 * Editor analytics for user interactions with the profiling tools.
 * Events are recorded only in simplified (UEFN) mode; regular Unreal Insights usage is not recorded.
 */
class FInsightsAnalytics
{
public:
	/**
	 * @EventName TimingInsights.FrameSelected
	 * @Trigger When the user clicks a frame bar in the Frames track of the Timing Profiler, in simplified (UEFN) mode only.
	 * @Type Client
	 * @EventParam ToolSessionId Guid of the Timing Profiler window instance, shared with the other TimingInsights events.
	 * @EventParam TraceId Guid of the analysis session being viewed, shared with the other TimingInsights events.
	 * @EventParam FrameType Type of the clicked frame: Game or Rendering.
	 * @EventParam FrameIndex Index of the clicked frame within the trace.
	 * @EventParam FrameDurationSeconds Duration of the clicked frame, in seconds.
	 * @Owner Catalin Dragoiu
	 */
	static void FireEvent_TimingProfilerFrameSelected(const TCHAR* FrameType, int32 FrameIndex, double FrameDurationSeconds);

	/**
	 * @EventName TimingInsights.TimerSelected
	 * @Trigger When the user selects a timer, by clicking a timing event in the Timing view or a row in the Timers view, in simplified (UEFN)
	 *          mode only. Selections are recorded at most once per second and only when the selected timer, surface or analysis session changes.
	 * @Type Client
	 * @EventParam ToolSessionId Guid of the Timing Profiler window instance, shared with the other TimingInsights events.
	 * @EventParam TraceId Guid of the analysis session being viewed, shared with the other TimingInsights events.
	 * @EventParam Source Surface the timer was selected from: TimingView or TimersView.
	 * @EventParam TimerName Name of the selected timer.
	 * @EventParam EventDurationSeconds Duration of the clicked timing event instance, in seconds; only present for Source=TimingView.
	 * @Owner Catalin Dragoiu
	 */
	static void FireEvent_TimingProfilerTimerSelected(FStringView Source, FStringView TimerName, TOptional<double> EventDurationSeconds);
};

} // namespace UE::Insights
