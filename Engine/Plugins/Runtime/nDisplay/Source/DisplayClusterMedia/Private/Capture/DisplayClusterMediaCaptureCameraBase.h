// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Common/DisplayClusterMediaCameraCommon.h"
#include "Capture/DisplayClusterMediaCaptureViewportBase.h"


/**
 * Base camera capture adapter
 */
class FDisplayClusterMediaCaptureCameraBase
	: public FDisplayClusterMediaCaptureViewportBase
	, public FDisplayClusterMediaCameraCommon
{
public:

	FDisplayClusterMediaCaptureCameraBase(
		const FString& MediaId,
		const FString& ClusterNodeId,
		const FString& CameraId,
		const FString& CameraViewportId,
		UMediaOutput* MediaOutput,
		UDisplayClusterMediaOutputSynchronizationPolicy* SyncPolicy
	);

public:

	//~ Begin FDisplayClusterMediaCaptureViewport
	virtual bool GetCaptureSizeFromConfig(FIntPoint& OutSize) const override;
	//~ End FDisplayClusterMediaCaptureViewport

protected:

	/** Updates late OCIO state */
	virtual void UpdateLateOCIOState(IDisplayClusterViewport* Viewport) override;
};
