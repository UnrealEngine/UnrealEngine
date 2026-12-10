// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "InsightsCore/Timing/ViewModels/TimingEventsTrack.h"
#include "Timing/AIAwarenessTrackEvents.h"

namespace TraceServices
{
	class IAnalysisSession;
}

/** One AI agent's awareness over time; see FAIAwarenessTrackEvent for what each depth shows. */
class FAIAwarenessTimingTrack : public FTimingEventsTrack
{
	INSIGHTS_DECLARE_RTTI(FAIAwarenessTimingTrack, FTimingEventsTrack)

public:
	FAIAwarenessTimingTrack(const TraceServices::IAnalysisSession& InAnalysisSession, uint64 InAgentId, const FString& InName, const FAIAwarenessViewFilter* InViewFilter);

	uint64 GetAgentId() const { return AgentId; }

	virtual void BuildDrawState(ITimingEventsTrackDrawStateBuilder& Builder, const ITimingTrackUpdateContext& Context) override;
	virtual void InitTooltip(FTooltipDrawState& InOutTooltip, const ITimingEvent& InTooltipEvent) const override;
	/** Needed for hover, tooltips and selection: FTimingEventsTrack::GetEvent resolves events through it. */
	virtual const TSharedPtr<const ITimingEvent> SearchEvent(const FTimingEventSearchParameters& InSearchParameters) const override;

private:
	/** Rebuilds the cached events when the timeline changed, and tracks the session duration open-ended spans extend to. */
	void RefreshEvents();
	double GetEndTime(const FAIAwarenessTrackEvent& Event) const;

	const TraceServices::IAnalysisSession& AnalysisSession;
	uint64 AgentId = 0;
	uint32 CachedSerial = MAX_uint32;
	uint32 CachedFilterSerial = MAX_uint32;
	double SessionDuration = 0.0;
	const FAIAwarenessViewFilter* ViewFilter = nullptr;
	TArray<FAIAwarenessTrackEvent> Events;
};
