// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Globally-bound delegates for render asset streaming.

#pragma once

#include "Delegates/Delegate.h"

struct FRenderAssetStreamingStats;

/**
 * Broadcast on the game thread from UpdateResourceStreaming, once per streaming update cycle.
 *
 * Handlers run inline on the streaming update, so they must:
 *			- not re-enter the streamer (no BlockTillAllRequestsFinished, no adding or removing streaming assets)
 *			- be cheap, or queue the work; this is raised every update cycle
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnStreamingStatsGathered, const FRenderAssetStreamingStats&);

struct UE_EXPERIMENTAL(6.0, "Render asset streaming delegates are experimental and the API is subject to change.") FRenderAssetStreamingDelegates
{
	static ENGINE_API FOnStreamingStatsGathered OnStreamingStatsGathered;
};
