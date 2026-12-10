// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class FAIAwarenessProvider;
class FAIAwarenessSelection;
class FAIAwarenessTimeline;
class FAIAwarenessTimingViewExtender;
class FAIAwarenessViewFilter;
class IObjectTrackingProvider;
struct FAIAwarenessGroupThreatRecord;
struct FAIAwarenessNoiseRecord;
struct FAIAwarenessPerceivedRecord;
struct FAIAwarenessShareRecord;

namespace TraceServices
{
	class IAnalysisSession;
}

/** Spatial Insights layer drawing AI agents by alert level, noises with their audible radius, sensed stimuli, and awareness shared between NPCs and groups. */
class FAIAwarenessSpatialPlotViewExtender : public UE::Insights::SpatialProfiler::ISpatialPlotViewExtender
{
public:
	//~ Begin ISpatialPlotViewExtender Interface
	virtual void OnBeginSession(const TraceServices::IAnalysisSession& InAnalysisSession) override;
	virtual void OnEndSession() override;
	virtual FName GetLayerName() const override;
	virtual FText GetLayerDisplayName() const override;
	virtual void EnumerateMarkers(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotMarker&)> InCallback) override;
	virtual void EnumeratePolylines(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotPolyline&)> InCallback) override;
	virtual TOptional<UE::Insights::SpatialProfiler::FSpatialPlotLegend> GetLegend() const override;
	virtual bool ExtendContextMenu(FMenuBuilder& InOutMenuBuilder, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const override;
	virtual bool AppendTooltip(FTooltipDrawState& InOutTooltip, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const override;
	virtual void Tick(const UE::Insights::SpatialProfiler::FSpatialPlotViewExtenderTickParams& InTickParams) override;
	virtual uint32 GetChangeSerial() const override;
	virtual bool HasDataForSession(const TraceServices::IAnalysisSession& InAnalysisSession) const override;
	virtual bool HasControlPanel() const override;
	virtual TSharedPtr<SWidget> CreateControlPanel() override;
	//~ End ISpatialPlotViewExtender Interface

	/** How long stimuli, noises and shares stay on the map after they happen. */
	float GetLingerSeconds() const { return LingerSeconds; }
	void SetLingerSeconds(float InSeconds);

	bool GetShowPerAgentRanges() const { return bShowPerAgentRanges; }
	void SetShowPerAgentRanges(bool bInShow);

	/** Valid while PinSession() returns the session; callers must hold that pointer and a FAnalysisSessionReadScope on it. */
	const FAIAwarenessTimeline* GetTimeline() const;
	/**
	 * The session the Plot View began while it is still Insights' current session, otherwise null. The control panel is a
	 * separate tab that can outlive the Plot View, which is what reports the session's end, so it must use this rather
	 * than a raw pointer.
	 */
	TSharedPtr<const TraceServices::IAnalysisSession> PinSession() const;

	/** The timing view extender owns access to the Spatial timeline's time marker. */
	void SetTimingViewExtender(FAIAwarenessTimingViewExtender* InTimingViewExtender) { TimingViewExtender = InTimingViewExtender; }

	/** Shared stimulus category visibility (Hearing, Sight, ...). */
	void SetViewFilter(FAIAwarenessViewFilter* InViewFilter) { ViewFilter = InViewFilter; }
	FAIAwarenessViewFilter* GetViewFilter() const { return ViewFilter; }

	/** Shared NPC selection (map highlight and panel list). */
	void SetSelection(FAIAwarenessSelection* InSelection) { Selection = InSelection; }
	FAIAwarenessSelection* GetSelection() const { return Selection; }

	/** Moves the Spatial time marker to Time. False when the Spatial timeline isn't open. */
	bool JumpToTime(double Time);

	/** Moves the Spatial time marker to the first agent reaction. False when there is none or the Spatial timeline isn't open. */
	bool JumpToFirstAwarenessEvent();

private:
	/** Refreshes the agent list, the ObjectTracking lookup and the location cache when the trace or the current time changed. */
	void RefreshCaches(const FAIAwarenessTimeline& Timeline) const;
	/** Agent location at the current time: ObjectTracking first, event location when ObjectTracking never saw the agent. Unset when the agent isn't alive. */
	TOptional<FVector> GetAgentLocation(const FAIAwarenessTimeline& Timeline, uint64 AgentId) const;
	float GetFadeAlpha(double EventTime) const;
	bool IsCategoryVisible(const FString& Category) const;
	bool IsStimulusShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessPerceivedRecord& Perceived) const;
	bool IsNoiseShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessNoiseRecord& Noise) const;
	bool IsShareShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share) const;
	bool IsGroupThreatShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessGroupThreatRecord& Change) const;

	/** Valid between OnBeginSession and OnEndSession, which the Plot View calls; only the Plot View's own calls use it. */
	const TraceServices::IAnalysisSession* AnalysisSession = nullptr;
	TWeakPtr<const TraceServices::IAnalysisSession> WeakAnalysisSession;
	const FAIAwarenessProvider* Provider = nullptr;
	const IObjectTrackingProvider* ObjectTrackingProvider = nullptr;
	FAIAwarenessTimingViewExtender* TimingViewExtender = nullptr;
	FAIAwarenessViewFilter* ViewFilter = nullptr;
	FAIAwarenessSelection* Selection = nullptr;

	double CachedCurrentTraceTime = 0.0;
	float LingerSeconds = 2.0f;
	bool bShowPerAgentRanges = false;
	uint32 FilterChangeSerial = 0;

	// Caches rebuilt from the providers when their change serials move.
	mutable TArray<uint64> AgentIds;
	mutable TArray<uint64> GroupIds;
	mutable uint32 AgentListSerial = MAX_uint32;
	/** ObjectTracking world of the agents and groups in AgentIds and GroupIds. */
	mutable TMap<uint64, uint64> ObjectWorlds;
	mutable uint32 ObjectWorldsSerial = MAX_uint32;
	/** GetAgentLocation results at LocationsTime, shared by the markers and the polylines of one view update. */
	mutable TMap<uint64, TOptional<FVector>> Locations;
	mutable double LocationsTime = -1.0;
};
