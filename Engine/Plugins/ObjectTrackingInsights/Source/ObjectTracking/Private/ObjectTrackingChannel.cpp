// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectTrackingChannel.h"

#if UE_TRACE_OBJECT_TRACKING_ENABLED

namespace UE::ObjectTrackingTrace
{
	FOnObjectTrackingChannelToggled GOnObjectTrackingChannelToggled;
}

void FObjectTrackingChannel::OnToggled(bool bNewState)
{
	UE::ObjectTrackingTrace::GOnObjectTrackingChannelToggled.Broadcast(bNewState);
}

UE_TRACE_CHANNEL_CUSTOM_DEFINE(ObjectTrackingChannel, FObjectTrackingChannel, "Records location and events of tracked objects to the Spatial Insights view.", false)

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
