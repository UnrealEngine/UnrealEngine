// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_ENGINE

#include "Net/Core/Analytics/NetAnalytics.h"

/**
 * Server: the <predicts> runtime's data holder with the game NetDriver's FNetAnalyticsAggregator, sent as the "VersePredicts.ServerStats" event when the NetDriver shuts down.
 * Exists only when the game attached an analytics provider to the NetDriver and its NetAnalyticsAggregatorConfig enables the data name.
 */
struct FVersePredictsServerAnalyticsData : public FNetAnalyticsData
{
	virtual void SendAnalytics() override;
};

#endif // WITH_ENGINE
