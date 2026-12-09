// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"

/**
 * The mechanism the camera tool drives to move the viewport camera, and the source of the live camera
 * state the tool pulls each tick to keep external views (the toolbar widget) in sync. Plain C++ interface
 * (not a UINTERFACE) so FEditorViewportClient subclasses can implement it — mirrors
 * ICharacterLightingCameraProvider.
 *
 * The viewport client still OWNS the camera (it processes orbit/zoom/pan and renders); this interface is
 * only the command surface + state readout the tool talks to, so the tool itself carries no
 * FEditorViewportClient dependency.
 */
class ICharacterCameraViewportController
{
public:
	virtual ~ICharacterCameraViewportController() = default;

	/** Live camera state the tool pulls each tick (orbit-mode-aware; the controller performs any extraction). */
	struct FCameraViewState
	{
		/** World-space camera location. */
		FVector Location = FVector::ZeroVector;

		/** World-space camera rotation. */
		FRotator Rotation = FRotator::ZeroRotator;

		/** World-space look-at (orbit pivot). */
		FVector LookAt = FVector::ZeroVector;

		/** Field of view in degrees. */
		float FOV = 0.0f;

		/** True when the camera is in orbit mode. */
		bool bUsingOrbit = false;

		/** False while the viewport is still framing (transient transform); the tool suspends sync until settled. */
		bool bIsSettled = false;
	};

	/** Returns the current camera state. */
	virtual FCameraViewState GetCameraViewState() const = 0;

	/** Sets the world-space view rotation (applied before framing). */
	virtual void SetViewRotation(const FRotator& InRotation) = 0;

	/** Frames the camera on a world-space box (the controller performs the fit; bInstant skips interpolation). */
	virtual void FocusOnBox(const FBox& InBox, bool bInstant) = 0;

	/** Sets the camera field of view, in degrees. */
	virtual void SetCameraFOV(float InFOV) = 0;

	/** Enables or disables orbit-camera mode. */
	virtual void SetOrbitCamera(bool bEnable) = 0;

	/** Near clip plane distance (world units). */
	virtual float GetNearClipPlane() const = 0;
	virtual void SetNearClipPlane(float InNearPlane) = 0;

	/** Far clip plane override distance; 0 means "infinite" (no far clip). */
	virtual float GetFarClipPlaneOverride() const = 0;
	virtual void SetFarClipPlane(float InFarPlane) = 0;

	/** Whether camera movement speed scales with distance to the look-at point. */
	virtual bool IsUsingDistanceScaledCameraSpeed() const = 0;
	virtual void SetUseDistanceScaledCameraSpeed(bool bEnable) = 0;

	/** Restores the camera's field of view and near/far clip planes to the viewport's defaults. */
	virtual void ResetCameraToDefaults() = 0;
};
