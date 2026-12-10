// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "PrimitiveComponentId.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

struct FCollisionQueryParams;
class FEditorViewportClient;
class FSceneView;
struct FViewportCursorLocation;
class UObject;
class UTypedElementSelectionSet;
class UWorld;

namespace UE::Positioning
{
	class FDepthCapture;

	struct FObjectPositioningTraceResult
	{
		/** Enum representing the state of this result */
		enum EResultState
		{
			/** The trace found a valid hit target */
			HitSuccess,
			/** The trace found no valid targets, so chose a default position */
			Default,
			/** The trace failed entirely */
			Failed,
		};

		/** Constructor */
		FObjectPositioningTraceResult() : State(Failed), Location(0.f), SurfaceNormal(0.f, 0.f, 1.f) {}

		/** The state of this result */
		EResultState State = EResultState::Failed;

		/** The location of the preferred trace hit */
		FVector Location = FVector::ZeroVector;

		/** The surface normal of the trace hit */
		FVector SurfaceNormal = FVector::UnitZ();

		/** 
		 * Pointer to the object that was hit, if any.
		 * NOTE: This currently only works reliably for giving back an owning actor,
		 * if there is one, so it is not yet reliable otherwise.
		 */
		TWeakObjectPtr<UObject> HitObject;
	};

	/** 
	 * Trace the specified world to find a position to place an object. If nothing is hit, use a default
	 * position in front of the camera (determined by ULevelEditorViewportSettings::BackgroundDropDistance)
	 *
	 *	@param	Cursor			The cursor position and direction to trace at
	 *	@param	View			The scene view that we are tracing on
	 *	@param	CollisionQueryParams	Optional existing collision query parameters to 
	 *    use, except for TraceTag and bTraceComplex, which are overriden by the function.
	 *
	 *	@return	Result structure containing the location and normal of a trace hit, or a default position in front of the camera on failure
	*/
	UNREALED_API FObjectPositioningTraceResult TraceWorldForPositionWithDefault(const FViewportCursorLocation& Cursor, const FSceneView& View, FCollisionQueryParams* CollisionQueryParams);
	
	/** 
	 * Trace the specified world to find a position to place an object.
	 *
	 *	@param	Cursor			The cursor position and direction to trace at
	 *	@param	View			The scene view that we are tracing on
	 *	@param	CollisionQueryParams	Optional existing collision query parameters to 
	 *    use, except for TraceTag and bTraceComplex, which are overriden by the function.
	 *
	 *	@return	Result structure containing the location and normal of a trace hit, or empty on failure
	*/
	UNREALED_API FObjectPositioningTraceResult TraceWorldForPosition(const FViewportCursorLocation& Cursor, const FSceneView& View, FCollisionQueryParams* CollisionQueryParams);

	/** 
	 * Trace the specified world to find a position to place an object.
	 *
	 *	@param	World			The world to trace
	 *	@param	InSceneView		The scene view that we are tracing on
	 *	@param	RayStart		The start of the ray in world space
	 *	@param	RayEnd			The end of the ray in world space
	 *	@param	CollisionQueryParams	Optional existing collision query parameters to 
	 *    use, except for TraceTag and bTraceComplex, which are overriden by the function.
	 *
	 *	@return	Result structure containing the location and normal of a trace hit, or empty on failure
	*/
	UNREALED_API FObjectPositioningTraceResult TraceWorldForPosition(const UWorld& InWorld, const FSceneView& InSceneView, const FVector& RayStart, const FVector& RayEnd, FCollisionQueryParams* CollisionQueryParams);

	/**
	 * Whether a failed or suspiciously distant physics trace should fall back to a depth-buffer sample if
	 *  that one is closer. Used for object placement in worlds that have mostly non-queryable meshes.
	 */
	UE_EXPERIMENTAL(6.0, "This may change or be removed")
	UNREALED_API bool ShouldUseDepthFallback();

	/**
	 * When ShouldUseDepthFallback is true, how far a physics hit needs to be for us to consider using a depth
	 *  buffer fallback. This can be set quite high to catch just a case of hitting a queryable sky sphere in a world
	 *  where most meshes are not queryable, or could be set low if there is generally a mix of queryable and not
	 *  queryable geometry, and we want to try the depth buffer most of the time.
	 */
	UE_EXPERIMENTAL(6.0, "This may change or be removed")
	UNREALED_API double GetDepthFallbackSuspiciousHitDistance();

	/** 
	 * When comparing a physics hit against a depth buffer fallback, what proportion closer we should be to take
	 *  the depth buffer hit.
	 */
	UE_EXPERIMENTAL(6.0, "This may change or be removed")
	UNREALED_API float GetDepthFallbackRelativeDifferenceThreshold();

	/**
	 * If depth fallback is enabled and the given trace result failed or seems suspiciously far away, samples
	 *  a synchronous depth-buffer capture under the cursor and overrides TraceResult with the result if successful.
	 *
	 * @param Cursor Cursor information for the trace
	 * @param View View information, for doing the render or verifying that a cached render matches
	 * @param World World for the trace
	 * @param GatherIgnorePrimitiveIds Callback to get the primitive id's that shouldn't be used in the depth capture
	 *  (typically the items being placed or dragged).
	 * @param InOutDepthCapture If not null, the cached depth capture to use. It will be replaced if the provided
	 *  view information does not match (due to camera movement, e.g. a dolly during a drag). If a capture is performed,
	 *  this parameter gets set to the capture for caching. Note: if the cached capture does match but has a failed
	 *  status, it will not be retried.
	 * @param TraceResultInOut The physics trace result, to be conditionally updated
	 * @return true if TraceResult was overridden by the depth fallback
	 */
	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UE_EXPERIMENTAL(6.0, "This may change or be removed")
	UNREALED_API bool ConditionallyApplyDepthDropFallback(
		const FViewportCursorLocation& Cursor,
		const FSceneView& View,
		UWorld* World,
		TFunctionRef<void(TSet<FPrimitiveComponentId>&)> GatherIgnorePrimitiveIds,
		TSharedPtr<FDepthCapture>& InOutDepthCapture,
		FObjectPositioningTraceResult& TraceResultInOut);
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	struct UE_EXPERIMENTAL(6.0, "This may change or be removed") FMoveSelectionToCursorParams
	{
		/**
		 * If neither the physics trace nor the depth fallback finds anything under the cursor, intersect the cursor ray
		 *  with the horizontal plane at this Z before falling back to the default position in front of the camera.
		 *  Only used in perspective views.
		 */
		TOptional<double> GroundPlaneZ;

		/**
		 * Rotate the selection about the pivot so that the up axis of the gizmo's local frame matches the normal of the
		 *  surface. Only applied to physics trace hits, since the fallbacks don't have a surface normal.
		 */
		bool bAlignToSurfaceNormal = false;
	};

	/**
	 * Moves the manipulable elements of the selection so that the viewport's gizmo pivot lands on the surface under
	 *  the mouse cursor. Falls back to a position in front of the camera when nothing is hit (like drag-and-drop).
	 *
	 * @param InViewportClient Viewport whose cursor, view and mode tools (for the pivot) are used
	 * @param InSelectionSet Selection to move; the elements that end up moving are excluded from the trace
	 * @param InParams Optional parameters
	 * @return true if anything was moved
	 */
	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UE_EXPERIMENTAL(6.0, "This may change or be removed")
	UNREALED_API bool MoveSelectionToCursor(
		FEditorViewportClient& InViewportClient,
		const UTypedElementSelectionSet& InSelectionSet,
		const FMoveSelectionToCursorParams& InParams = FMoveSelectionToCursorParams());
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}