// Copyright Epic Games, Inc. All Rights Reserved.

#include "Capture/DisplayClusterMediaCaptureCameraBase.h"

#include "Components/DisplayClusterICVFXCameraComponent.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterRootActor.h"
#include "IDisplayCluster.h"
#include "Game/IDisplayClusterGameManager.h"

#include "DisplayClusterMediaLog.h"


FDisplayClusterMediaCaptureCameraBase::FDisplayClusterMediaCaptureCameraBase(
	const FString& InMediaId,
	const FString& InClusterNodeId,
	const FString& InCameraId,
	const FString& InCameraViewportId,
	UMediaOutput* InMediaOutput,
	UDisplayClusterMediaOutputSynchronizationPolicy* InSyncPolicy
)
	: FDisplayClusterMediaCaptureViewportBase(InMediaId, InClusterNodeId, InCameraViewportId, InMediaOutput, InSyncPolicy)
	, FDisplayClusterMediaCameraCommon(InCameraId)
{
}

bool FDisplayClusterMediaCaptureCameraBase::GetCaptureSizeFromConfig(FIntPoint& OutSize) const
{
	const UDisplayClusterICVFXCameraComponent* const ICVFXCameraComponent = GetCameraComponent();
	if (!ICVFXCameraComponent)
	{
		return false;
	}

	const FDisplayClusterConfigurationICVFX_CameraSettings& CameraSettings = ICVFXCameraComponent->GetCameraSettingsICVFX();

	if (CameraSettings.CustomFrustum.bEnable)
	{
		OutSize = CameraSettings.CustomFrustum.EstimatedOverscanResolution;
	}
	else
	{
		OutSize = CameraSettings.CustomFrustum.InnerFrustumResolution;
	}

	return true;
}


void FDisplayClusterMediaCaptureCameraBase::UpdateLateOCIOState(IDisplayClusterViewport* Viewport)
{
	FLateOCIOData NewLateOCIOConfiguration;

	// Get current late OCIO parameters from the camera component
	FDisplayClusterMediaCameraCommon::GetLateOCIOParameters(NewLateOCIOConfiguration.bLateOCIO, NewLateOCIOConfiguration.bTransferPQ);

	// And store/update for current frame
	SetLateOCIO(NewLateOCIOConfiguration);
}
