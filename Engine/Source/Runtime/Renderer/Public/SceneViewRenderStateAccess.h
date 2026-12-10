// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "RenderGraphFwd.h"
#include "RHIDefinitions.h"
#include "Templates/PimplPtr.h"

class FLandscapeRayTracingStateList;
class FRDGBuilder;
class FRDGPooledBuffer;
class FSceneView;
struct FViewMatrices;

/**
 * Accessors for render side data in the scene view state using a FSceneView.
 *
 * View render state is produced while a view is being rendered, and reading it anywhere else is a bug.
 * These are for modules outside the Renderer that run during rendering.
 * 
 * Game thread access to view state is being migrated to other paths, so do not add game thread callers here.
 *
 * Each accessor returns a documented default when the view has no state.
 * Set r.SceneViewRenderStateAccess.ValidateThread to assert on callers that are not on the render thread.
 */
namespace UE::SceneViewRenderStateAccess
{
	/** Returns the last average scene luminance for the view, or zero if it has no eye adaptation state. */
	RENDERER_API float GetLastAverageSceneLuminance(const FSceneView& InView);

	/** Returns the last eye adaptation exposure for the view, or zero if it has no eye adaptation state. */
	RENDERER_API float GetLastEyeAdaptationExposure(const FSceneView& InView);

	/** Tells whether the eye adaptation buffer exists, without allocating it. */
	RENDERER_API bool HasValidEyeAdaptationBuffer(const FSceneView& InView);

	/**
	 * Returns the eye adaptation buffer. Does not allocate.
	 * Only call this when HasValidEyeAdaptationBuffer returns true; asserts otherwise.
	 */
	RENDERER_API FRDGPooledBuffer* GetEyeAdaptationBuffer(const FSceneView& InView);

	/**
	 * Returns the pre exposure scale applied to scene color, or 1 if the view has no state.
	 * Produced on the render thread, so only meaningful while the view is being rendered.
	 */
	RENDERER_API float GetPreExposure(const FSceneView& InView);

	/** Returns the view's volumetric cloud reconstruction texture, or null if the view has no state. */
	RENDERER_API FRDGTextureRef GetVolumetricCloudTexture(const FSceneView& InView, FRDGBuilder& GraphBuilder);

	/** Returns the UV scale for the volumetric cloud texture, or a unit scale if the view has no state. */
	RENDERER_API FVector2f GetVolumetricCloudTextureUVScale(const FSceneView& InView);

	/** Returns the UV max for the volumetric cloud texture, or a unit max if the view has no state. */
	RENDERER_API FVector2f GetVolumetricCloudTextureUVMax(const FSceneView& InView);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	/**
	 * Returns the matrices captured when rendering was frozen, or null if the view is not frozen or has no state.
	 * Culling runs against these so the frozen view can be inspected.
	 */
	RENDERER_API const FViewMatrices* GetFrozenViewMatrices(const FSceneView& InView);
#endif

#if RHI_RAYTRACING
	/** Returns the view's landscape ray tracing states, or null if the view has no state. */
	RENDERER_API FLandscapeRayTracingStateList* GetLandscapeRayTracingStates(const FSceneView& InView);

	/** Hands the view's landscape ray tracing states to the render state. Does nothing if the view has no state. */
	RENDERER_API void SetLandscapeRayTracingStates(const FSceneView& InView, TPimplPtr<FLandscapeRayTracingStateList>&& InStates);
#endif
}
