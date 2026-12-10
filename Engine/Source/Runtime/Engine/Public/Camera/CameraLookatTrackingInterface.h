// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "CameraLookatTrackingInterface.generated.h"

UINTERFACE(MinimalAPI)
class UCameraLookatTrackingInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * Implemented by actors (e.g. ACineCameraActor) that compute a look-at tracking rotation for their camera.
 * Lets UCameraComponent apply that rotation without taking a link dependency on the CinematicCamera module.
 */
class ICameraLookatTrackingInterface
{
	GENERATED_BODY()

public:
	/**
	 * If a look-at tracking rotation was computed for the given frame, output it and return true.
	 *
	 * @param FrameNumber  The frame to query (typically GFrameNumber).
	 * @param OutRotation  Receives the world rotation if one is available for this frame.
	 * @return true if a rotation was available for FrameNumber.
	 */
	virtual bool GetCameraLookatTrackingRotationForFrame(uint32 FrameNumber, FRotator& OutRotation) const = 0;
};
