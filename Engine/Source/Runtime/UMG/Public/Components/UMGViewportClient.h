// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Camera/CameraTypes.h"
#include "SceneManagement.h"
#include "SceneViewStateReference.h"
#include "ViewportClient.h"

class FCanvas;
class FPreviewScene;
class FSceneView;
class FSceneViewFamily;

/**
* Stores the transformation data for the viewport camera
*/
struct FUMGViewportCameraTransform
{
public:
	UMG_API FUMGViewportCameraTransform();

	/** Sets the transform's location */
	UMG_API void SetLocation(const FVector& Position);

	/** Sets the transform's rotation */
	void SetRotation(const FRotator& Rotation)
	{
		ViewRotation = Rotation;
	}

	/** Sets the location to look at during orbit */
	void SetLookAt(const FVector& InLookAt)
	{
		LookAt = InLookAt;
	}

	/** Set the ortho zoom amount */
	void SetOrthoZoom(float InOrthoZoom)
	{
		OrthoZoom = InOrthoZoom;
	}

	/** @return The transform's location */
	const FVector& GetLocation() const { return ViewLocation; }

	/** @return The transform's rotation */
	const FRotator& GetRotation() const { return ViewRotation; }

	/** @return The look at point for orbiting */
	const FVector& GetLookAt() const { return LookAt; }

	/** @return The ortho zoom amount */
	float GetOrthoZoom() const { return OrthoZoom; }

	/**
	* Animates from the current location to the desired location
	*
	* @param InDesiredLocation	The location to transition to
	* @param bInstant			If the desired location should be set instantly rather than transitioned to over time
	*/
	UMG_API void TransitionToLocation(const FVector& InDesiredLocation, bool bInstant);

	/**
	* Updates any current location transitions
	*
	* @return true if there is currently a transition
	*/
	UMG_API bool UpdateTransition();

	/**
	* Computes a matrix to use for viewport location and rotation when orbiting
	*/
	UMG_API FMatrix ComputeOrbitMatrix() const;
private:
	/** The time when a transition to the desired location began */
	double TransitionStartTime;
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
};


class FUMGViewportClient : public FCommonViewportClient, public FViewElementDrawer
{
public:
	UMG_API FUMGViewportClient(FPreviewScene* InPreviewScene = nullptr);
	UMG_API virtual ~FUMGViewportClient();

	using FViewElementDrawer::Draw;

	// FViewportClient interface
	UMG_API virtual UWorld* GetWorld() const override;
	UMG_API virtual void Draw(const FViewportDrawContext& DrawContext) override;

	// FUMGViewportClient

	UMG_API virtual void Tick(float InDeltaTime);

	UMG_API virtual FSceneView* CalcSceneView(FSceneViewFamily* ViewFamily);

	/**
	 * @return The scene being rendered in this viewport
	 */
	UMG_API virtual FSceneInterface* GetScene() const;


	UMG_API bool IsAspectRatioConstrained() const;

	UMG_API void SetBackgroundColor(FLinearColor InBackgroundColor);
	UMG_API FLinearColor GetBackgroundColor() const;

	/** Sets the location of the viewport's camera */
	void SetViewLocation(const FVector& NewLocation)
	{
		ViewTransform.SetLocation(NewLocation);
	}

	/** Sets the rotation of the viewport's camera */
	void SetViewRotation(const FRotator& NewRotation)
	{
		ViewTransform.SetRotation(NewRotation);
	}

	/**
	* Sets the look at location of the viewports camera for orbit *
	*
	* @param LookAt The new look at location
	* @param bRecalculateView	If true, will recalculate view location and rotation to look at the new point immediatley
	*/
	void SetLookAtLocation(const FVector& LookAt, bool bRecalculateView = false)
	{
		ViewTransform.SetLookAt(LookAt);

		if (bRecalculateView)
		{
			FMatrix OrbitMatrix = ViewTransform.ComputeOrbitMatrix();
			OrbitMatrix = OrbitMatrix.InverseFast();

			ViewTransform.SetRotation(OrbitMatrix.Rotator());
			ViewTransform.SetLocation(OrbitMatrix.GetOrigin());
		}
	}

	/** Sets ortho zoom amount */
	void SetOrthoZoom(float InOrthoZoom)
	{
		// A zero ortho zoom is not supported and causes NaN/div0 errors
		check(InOrthoZoom != 0);
		ViewTransform.SetOrthoZoom(InOrthoZoom);
	}

	/** @return the current viewport camera location */
	const FVector& GetViewLocation() const
	{
		return ViewTransform.GetLocation();
	}

	/** @return the current viewport camera rotation */
	const FRotator& GetViewRotation() const
	{
		return ViewTransform.GetRotation();
	}

	/** @return the current look at location */
	const FVector& GetLookAtLocation() const
	{
		return ViewTransform.GetLookAt();
	}

	/** @return the current ortho zoom amount */
	float GetOrthoZoom() const
	{
		return ViewTransform.GetOrthoZoom();
	}

	/** @return The number of units per pixel displayed in this viewport */
	UMG_API float GetOrthoUnitsPerPixel(const FViewport* Viewport) const;

	void SetEngineShowFlags(FEngineShowFlags InEngineShowFlags)
	{
		EngineShowFlags = InEngineShowFlags;
	}

	FMatrix GetViewProjectionMatrix() const;

protected:

	/** The scene used for the viewport. Owned externally */
	FPreviewScene* PreviewScene;

	FMinimalViewInfo ViewInfo;

	FLinearColor BackgroundColor;

	/** Viewport camera transform data */
	FUMGViewportCameraTransform ViewTransform;

	FViewport* Viewport;

	/** The viewport's scene view state. */
	FSceneViewStateReference ViewState;

	/** A set of flags that determines visibility for various scene elements. */
	FEngineShowFlags EngineShowFlags;

	FMatrix CachedViewProjectionMatrix;
};
