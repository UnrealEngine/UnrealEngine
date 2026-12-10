// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Axis.h"
#include "ShowFlags.h"
#include "UnrealWidgetFwd.h"
#include "ViewportClient.h"
#include "LevelViewportType.h"
#include "ViewportCameraTransform.h"

#define UE_API EDITORVIEWPORT_API

/** Divisor damping the orthographic mouse-wheel zoom step (viewport-core camera constant). */
#define CAMERA_ZOOM_DAMPEN			200.f

class AActor;
class FEditorModeTools;
struct FEditorViewportCameraSpeedSettings;
class FSceneInterface;
class FSceneView;
class FSceneViewFamily;
class FViewport;
struct FGizmoState;
class FPreviewScene;
struct FViewportClientNavigationHelper;
class HHitProxy;
class IEditorModeInteractionContext;

/**
 * Shared base class for editor viewport clients.
 *
 * Holds the data and behaviour that is free of any UnrealEd-editor dependency (camera transforms,
 * viewport type, show flags, near/far planes) so that non-UnrealEd modules can interact with an
 * editor viewport client through this base without linking UnrealEd. The concrete editor viewport
 * client (FEditorViewportClient) derives from this and implements the remaining, editor-entangled
 * surface as overrides of the pure virtuals declared here.
 */
class FEditorViewportClientBase : public FCommonViewportClient
{
public:
	UE_API FEditorViewportClientBase();
	UE_API virtual ~FEditorViewportClientBase();

	/** @return the viewport this client is rendering into */
	FViewport* GetViewport() const { return Viewport; }

	/** @return the index of this view in the editor's list of views */
	int32 GetViewIndex() const { return ViewIndex; }

	/** Gets ViewportCameraTransform object for the current viewport type */
	FViewportCameraTransform& GetViewTransform() { return IsPerspective() ? ViewTransformPerspective : ViewTransformOrthographic; }

	const FViewportCameraTransform& GetViewTransform() const { return IsPerspective() ? ViewTransformPerspective : ViewTransformOrthographic; }

	/** Sets the location of the viewport's camera */
	void SetViewLocation( const FVector& NewLocation ) { GetViewTransform().SetLocation(NewLocation); }

	/** Sets the location of the viewport's camera */
	void SetViewRotation( const FRotator& NewRotation ) { GetViewTransform().SetRotation(NewRotation); }

	/**
	 * Sets the look at location of the viewports camera for orbit *
	 *
	 * @param LookAt The new look at location
	 * @param bRecalulateView	If true, will recalculate view location and rotation to look at the new point immediatley
	 */
	void SetLookAtLocation( const FVector& LookAt, bool bRecalculateView = false )
	{
		FViewportCameraTransform& ViewTransform = GetViewTransform();

		ViewTransform.SetLookAt(LookAt);

		if( bRecalculateView )
		{
			FMatrix OrbitMatrix = ViewTransform.ComputeOrbitMatrix();
			OrbitMatrix = OrbitMatrix.InverseFast();

			ViewTransform.SetRotation(OrbitMatrix.Rotator());
			ViewTransform.SetLocation(OrbitMatrix.GetOrigin());
		}
	}

	/** Sets ortho zoom amount */
	void SetOrthoZoom( float InOrthoZoom )
	{
		FViewportCameraTransform& ViewTransform = GetViewTransform();

		// A zero ortho zoom is not supported and causes NaN/div0 errors
		check(InOrthoZoom != 0);
		ViewTransform.SetOrthoZoom(InOrthoZoom);
	}

	/** @return the current viewport camera location */
	const FVector& GetViewLocation() const { return GetViewTransform().GetLocation(); }

	/** @return the current viewport camera rotation */
	const FRotator& GetViewRotation() const { return GetViewTransform().GetRotation(); }

	/** @return the current look at location */
	const FVector& GetLookAtLocation() const { return GetViewTransform().GetLookAt(); }

	/** @return the current ortho zoom amount */
	float GetOrthoZoom() const { return GetViewTransform().GetOrthoZoom(); }

	/** @return The number of units per pixel displayed in this viewport */
	virtual float GetOrthoUnitsPerPixel(const FViewport* Viewport) const = 0;

	/** Returns true if this viewport is perspective. */
	inline bool IsPerspective() const { return GetViewportType() == LVT_Perspective; }

	/** Returns true if this viewport is orthogonal. */
	UE_API virtual bool IsOrtho() const override;

	/** Callback for checking the camera lock flag. */
	UE_API bool IsCameraLocked() const;

	/**
	 * @return The scene being rendered in this viewport
	 */
	UE_API virtual FSceneInterface* GetScene() const;

	/** Get the near clipping plane for this viewport. */
	UE_API virtual float GetNearClipPlane() const;

	/** Override the near clipping plane. Set to a negative value to disable the override. */
	UE_API virtual void OverrideNearClipPlane(float InNearPlane);

	/** Get the far clipping plane override for this viewport. */
	UE_API virtual float GetFarClipPlaneOverride() const;

	/** Override the far clipping plane. Set to a negative value to disable the override. */
	UE_API virtual void OverrideFarClipPlane(const float InFarPlane);

	/** Editor mode tool manager being used for this viewport client */
	virtual FEditorModeTools* GetModeTools() const = 0;

	/** The mode tool manager's module-clean interaction surface (same object as GetModeTools()) */
	virtual IEditorModeInteractionContext* GetModeInteractionContext() const = 0;

	/** @return the navigation helper used to feed external camera movement into this viewport */
	virtual FViewportClientNavigationHelper* GetViewportNavigationHelper() const = 0;

	virtual bool BeginTransform(const FGizmoState& InState) { return false; }
	virtual bool EndTransform(const FGizmoState& InState) { return false; }
	virtual bool OnTransformCanceled(const FGizmoState& InState) { return EndTransform(InState); }

	/**
	 * Returns the effective viewport type (taking into account any actor locking or camera possession)
	 */
	virtual ELevelViewportType GetViewportType() const = 0;

	/**
	 * Set the viewport type of the client
	 */
	virtual void SetViewportType( ELevelViewportType InViewportType ) = 0;

	/**
	 * Configures the specified FSceneView object with the view and projection matrices for this viewport.
	 */
	virtual FSceneView* CalcSceneView(FSceneViewFamily* ViewFamily, const int32 StereoViewIndex = INDEX_NONE) = 0;

	/**
	 * Called when the user clicks in the viewport
	 */
	virtual void ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY) = 0;

	/**
	 * Called to give the viewport client a chance to handle widgets being moved
	 */
	virtual bool InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale) = 0;

	/**
	 * Translates the viewport camera by the specified amount.
	 */
	virtual void TranslateViewportCamera(const FVector& InTranslation) = 0;

	/**
	 * Moves the viewport camera according to the specified drag and rotation.
	 */
	virtual void MoveViewportCamera( const FVector& InDrag, const FRotator& InRot, bool bDollyCamera = false ) = 0;

	virtual void UpdateLinkedOrthoViewports( bool bInvalidate = false ) = 0;

	/** @return Whether or not to orbit the camera */
	virtual bool ShouldOrbitCamera() const = 0;

	/**
	 * Invalidates this viewport and optionally child views.
	 */
	virtual void Invalidate(bool bInvalidateChildViews=true, bool bInvalidateHitProxies=true) = 0;

	/**
	 * @return The current display mode for transform widget
	 */
	virtual UE::Widget::EWidgetMode GetWidgetMode() const = 0;

	/**
	 * Sets the current axis being manipulated by the transform widget
	 */
	virtual void SetCurrentWidgetAxis( EAxisList::Type InAxis ) = 0;

	/** Whether the widget should be drawn. */
	virtual bool GetShowWidget() const = 0;

	/**
	 * @return The world space location of the transform widget
	 */
	virtual FVector GetWidgetLocation() const = 0;

	/**
	 * @return The current coordinate system for drawing and input of the transform widget.
	 */
	virtual FMatrix GetWidgetCoordSystem() const = 0;

	/**
	 * @return The coordinate system space (world or local) to display the widget in
	 */
	virtual ECoordSystem GetWidgetCoordSystemSpace() const = 0;

	/** Gets the settings that control camera speed for this viewport */
	virtual const FEditorViewportCameraSpeedSettings& GetCameraSpeedSettings() const = 0;

	/** Sets the camera speed settings for this viewport */
	virtual void SetCameraSpeedSettings(const FEditorViewportCameraSpeedSettings& InCameraSpeedSettings) = 0;

	/** True if the window is maximized or floating */
	virtual bool IsVisible() const = 0;

	/** @return True if viewport is in realtime mode, false otherwise. */
	virtual bool IsRealtime() const = 0;

	/** @return True if this level viewport can be used to view Simulate in Editor sessions */
	virtual bool IsSimulateInEditorViewport() const = 0;

	/** If true, this is a level editor viewport */
	virtual bool IsLevelEditorClient() const { return false; }

	/** @return the layers hidden in this view (level editor viewports only) */
	virtual TArray<FName> GetViewHiddenLayers() const { return {}; }

	/** @return true if the passed in volume is visible in this view (level editor viewports only) */
	virtual bool IsVolumeVisibleInViewport(const AActor& VolumeActor) const { return false; }

	/** @return the FPreviewScene used by this viewport client, if any */
	virtual FPreviewScene* GetViewportPreviewScene() { return nullptr; }

public:

	FViewport*				Viewport;

	/** Viewport camera transform data for perspective viewports */
	FViewportCameraTransform		ViewTransformPerspective;

	/** Viewport camera transform data for orthographic viewports */
	FViewportCameraTransform		ViewTransformOrthographic;

	/** The viewport type. */
	ELevelViewportType		ViewportType;

	/** A set of flags that determines visibility for various scene elements. */
	FEngineShowFlags		EngineShowFlags;

	/** Previous value for engine show flags, used for toggling. */
	FEngineShowFlags		LastEngineShowFlags;

	/** Index of this view in the editor's list of views */
	int32 ViewIndex;

	/** True if the orbit camera is currently being used */
	bool bUsingOrbitCamera;

protected:

	/** Camera Lock or not **/
	bool bCameraLock;

	/** near plane adjustable for each editor view, if < 0 GNearClippingPlane should be used. */
	float NearPlane;

	/** If > 0, overrides the view's far clipping plane with a plane at the specified distance. */
	float FarPlane;
};

#undef UE_API
