// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "Math/Vector.h"
#include "Math/Rotator.h"
#include "Math/Matrix.h"
#include "Misc/AssertionMacros.h"
#include "Templates/SharedPointer.h"
#include "EngineDefines.h"

#define UE_API EDITORVIEWPORT_API

class SWidget;
struct FCurveSequence;

/**
 * Stores the transformation data for the viewport camera
 */
struct FViewportCameraTransform
{
public:
	UE_API FViewportCameraTransform();

	/** Sets the transform's location */
	UE_API void SetLocation( const FVector& Position );

	/** Sets the transform's rotation */
	void SetRotation( const FRotator& Rotation )
	{
		ViewRotation = Rotation;
	}

	/** Sets the location to look at during orbit */
	void SetLookAt( const FVector& InLookAt )
	{
		LookAt = InLookAt;
	}

	/** Set the ortho zoom amount */
	void SetOrthoZoom( float InOrthoZoom )
	{
		ensure(InOrthoZoom >= MIN_ORTHOZOOM && InOrthoZoom <= MAX_ORTHOZOOM);
		OrthoZoom = InOrthoZoom;
	}

	void SetMaxLocation( double InMaxLocation )
	{
		MaxLocation = InMaxLocation;
	}

	/** Check if transition curve is playing. */
	UE_API bool IsPlaying();

	/** @return The transform's location */
	inline const FVector& GetLocation() const { return ViewLocation; }

	/** @return The transform's rotation */
	inline const FRotator& GetRotation() const { return ViewRotation; }

	/** @return The look at point for orbiting */
	inline const FVector& GetLookAt() const { return LookAt; }

	/** @return The ortho zoom amount */
	inline float GetOrthoZoom() const { return OrthoZoom; }

	/**
	 * Animates from the current location to the desired location
	 *
	 * @param InDesiredLocation	The location to transition to
	 * @param bInstant			If the desired location should be set instantly rather than transitioned to over time
	 */
	UE_API void TransitionToLocation( const FVector& InDesiredLocation, TWeakPtr<SWidget> EditorViewportWidget, bool bInstant );

	/**
	 * Updates any current location transitions
	 *
	 * @return true if there is currently a transition
	 */
	UE_API bool UpdateTransition();

	/**
	 * Computes a matrix to use for viewport location and rotation when orbiting
	 */
	UE_API FMatrix ComputeOrbitMatrix() const;

private:
	/** The time when a transition to the desired location began */
	//double TransitionStartTime;

	/** Curve for animating between locations */
	TSharedPtr<struct FCurveSequence> TransitionCurve;
	/** Current viewport Position. */
	FVector	ViewLocation;
	/** Current Viewport orientation; valid only for perspective projections. */
	FRotator ViewRotation;
	/** Desired viewport location when animating between two locations */
	FVector	DesiredLocation;
	/** When orbiting, the point we are looking at */
	FVector LookAt;
	/** Viewport start location when animating to another location */
	FVector StartLocation;
	/** Ortho zoom amount */
	float OrthoZoom;
	/** Location is clamped to a box around the origin with this radius */
	double MaxLocation;
};

#undef UE_API
