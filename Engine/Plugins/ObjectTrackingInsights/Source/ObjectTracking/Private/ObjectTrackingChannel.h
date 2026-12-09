// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ObjectTrackingTrace.h"

#if UE_TRACE_OBJECT_TRACKING_ENABLED

#include "Delegates/DelegateCombinations.h"
#include "Trace/Detail/Channel.h"
#include "Trace/Trace.h"

namespace UE::ObjectTrackingTrace
{
	// Broadcast when the trace channel is toggled. Can be emitted from a worker thread.
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnObjectTrackingChannelToggled, bool /*bNewState*/);
	extern FOnObjectTrackingChannelToggled GOnObjectTrackingChannelToggled;
}

// Custom channel to broadcast an event when toggled (on or off).
class FObjectTrackingChannel : public UE::Trace::FChannel
{
	virtual void OnToggled(bool bNewState) override;
};

UE_TRACE_CHANNEL_CUSTOM_EXTERN(ObjectTrackingChannel, FObjectTrackingChannel)

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
