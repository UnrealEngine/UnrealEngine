// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceSubsystem.h"
#include "Net/Core/Analytics/NetAnalytics.h"
#include "UObject/WeakObjectPtr.h"

/**
 * Server: Cadence's data holder with the game NetDriver's FNetAnalyticsAggregator, sent as the "Cadence.ServerStats" event when the NetDriver shuts down.
 * Worlds the NetDriver outlives (seamless travel) fold their snapshot into Accumulated at cleanup; the live world's snapshot is read at send time.
 */
struct FCadenceServerAnalyticsData : public FNetAnalyticsData
{
	TWeakObjectPtr<UCadenceSubsystem> Subsystem;
	FCadenceAnalyticsSnapshot Accumulated;

	virtual void SendAnalytics() override;
};
