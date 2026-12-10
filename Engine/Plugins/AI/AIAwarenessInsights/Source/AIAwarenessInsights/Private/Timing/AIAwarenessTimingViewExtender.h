// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewExtender.h"
#include "Templates/SharedPointer.h"

class FAIAwarenessViewFilter;
class FAIAwarenessTimingTrack;

/**
 * Adds one Timing Insights track per AI agent of the AIAwareness trace. Every timing view (the main Timing Insights tab
 * and the Spatial Insights timeline) gets its own tracks.
 */
class FAIAwarenessTimingViewExtender : public UE::Insights::Timing::ITimingViewExtender
{
public:
	//~ Begin ITimingViewExtender Interface
	virtual void OnBeginSession(UE::Insights::Timing::ITimingViewSession& InSession) override;
	virtual void OnEndSession(UE::Insights::Timing::ITimingViewSession& InSession) override;
	virtual void Tick(const UE::Insights::Timing::FTimingViewExtenderTickParams& Params) override;
	virtual void ExtendOtherTracksFilterMenu(UE::Insights::Timing::ITimingViewSession& InSession, FMenuBuilder& InMenuBuilder) override;
	//~ End ITimingViewExtender Interface

	/** Shared stimulus category visibility; tracks leave out hidden categories. */
	void SetViewFilter(const FAIAwarenessViewFilter* InViewFilter) { ViewFilter = InViewFilter; }

	/** Moves the Spatial Insights time marker (which drives the Spatial layers) to Time. False when that view isn't open. */
	bool JumpSpatialViewTo(double Time);

private:
	struct FViewState
	{
		TMap<uint64, TSharedPtr<FAIAwarenessTimingTrack>> TracksByAgent;
		uint32 CachedSerial = MAX_uint32;
		uint32 CachedFilterSerial = MAX_uint32;
	};

	void SetTracksVisible(bool bInVisible);

	TMap<UE::Insights::Timing::ITimingViewSession*, FViewState> Views;
	bool bTracksVisible = true;
	const FAIAwarenessViewFilter* ViewFilter = nullptr;
};
