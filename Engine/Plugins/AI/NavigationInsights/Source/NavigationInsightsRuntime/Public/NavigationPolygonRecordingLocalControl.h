// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "NavigationPolygonRecordingMessages.h"

namespace UE::NavigationInsights
{
	/**
	 * Applies a request with remote control rules without the message bus. Game thread only; both process identities must match, including queries.
	 * Returns Unavailable with RecordingUnavailable when no control exists or on wrong-thread misuse.
	 */
	NAVIGATIONINSIGHTSRUNTIME_API FNavigationPolygonRecordingStatusMessage ApplyLocalPolygonRecordingRequest(
		const FNavigationPolygonRecordingRequestMessage& Request);

	/** Applies an editor viewpoint with remote viewpoint rules without the message bus. Game thread only; returns whether the runtime kept it. */
	NAVIGATIONINSIGHTSRUNTIME_API bool ApplyLocalPolygonRecordingViewpoint(
		const FNavigationPolygonRecordingViewpointMessage& Viewpoint);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnNavigationPolygonRecordingStatus, const FNavigationPolygonRecordingStatusMessage&);

	/** Returns the game-thread status delegate, including record-start and stop snapshots published without a message bus. Bind and unbind on the game thread. */
	NAVIGATIONINSIGHTSRUNTIME_API FOnNavigationPolygonRecordingStatus& OnLocalPolygonRecordingStatus();
}

