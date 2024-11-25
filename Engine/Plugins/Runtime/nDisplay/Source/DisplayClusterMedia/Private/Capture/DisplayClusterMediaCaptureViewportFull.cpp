// Copyright Epic Games, Inc. All Rights Reserved.

#include "Capture/DisplayClusterMediaCaptureViewportFull.h"


FDisplayClusterMediaCaptureViewportFull::FDisplayClusterMediaCaptureViewportFull(
	const FString& InMediaId,
	const FString& InClusterNodeId,
	const FString& InViewportId,
	UMediaOutput* InMediaOutput,
	UDisplayClusterMediaOutputSynchronizationPolicy* SyncPolicy
)
	: FDisplayClusterMediaCaptureViewportBase(InMediaId, InClusterNodeId, InViewportId, InMediaOutput, SyncPolicy)
{
}
