// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Math/MathFwd.h"
#include "Math/NumericLimits.h"
#include "Math/Vector.h"
#include "RendererInterface.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"

#include "ShaderParameters/DisplayClusterShaderParameters_Bloom.h"

#include <atomic>

class ADisplayClusterRootActor;
class FDisplayClusterViewport;
class FDisplayClusterViewport_Context;
class FDisplayClusterViewportConfiguration;
class FRDGBuilder;
class FSceneView;
class UDisplayClusterCameraComponent;
struct FMinimalViewInfo;
struct FPostProcessMaterialInputs;
struct FScreenPassTexture;

namespace UE::DisplayCluster::Bloom
{
	class FMapRenderer;

	/**
	 * Returns the ViewPoint the bloom map is rendered at: the named ViewPoint component of the root actor, or its default
	 * ViewPoint when the name is empty. nullptr if there is no such component.
	 */
	UDisplayClusterCameraComponent* FindMapViewPoint(const ADisplayClusterRootActor& InRootActor, const FString& InViewPointId);

	/**
	 * The ViewPoint's own view, before any projection policy or viewport frustum changes it, and without overscan: the
	 * map is rendered at its location and the bloom is sized against its frame. With a Source Camera, it is the camera's.
	 */
	void GetMapView(const ADisplayClusterRootActor& InRootActor, const UDisplayClusterCameraComponent& InViewPoint, FMinimalViewInfo& OutViewInfo);
}

/**
 * nDisplay's bloom for the outer viewports (Stage Settings > Bloom Settings), in place of the engine's.
 *
 * Outer viewports of the bloom's ViewPoint blur their own image for the narrow stages and read the wide stages from a
 * map of the light around the ViewPoint, which they all share. The map comes from a map node over media, or this node
 * renders it when it receives none. Owned by a viewport manager and shared with its proxy. Viewport managers of the same
 * root actor that render their own map for different cluster nodes, such as a movie render's one per cluster node, share
 * its capture.
 *
 * Until the first map arrives, a view keeps the engine's bloom. A view that gets this bloom loses the engine's lens
 * flares and bloom dirt mask, which the engine draws only with its own Gaussian bloom.
 */
class FDisplayClusterBloom
	: public TSharedFromThis<FDisplayClusterBloom, ESPMode::ThreadSafe>
{
public:
	explicit FDisplayClusterBloom(const TSharedRef<FDisplayClusterViewportConfiguration, ESPMode::ThreadSafe>& InConfiguration);
	~FDisplayClusterBloom();

public:
	/**
	 * Game thread, after the context's view is calculated. Decides whether a viewport context gets this bloom this frame,
	 * and stores the ViewPoint frame its sizes are measured against, the same for every viewport of the ViewPoint. A
	 * viewport on a GPU other than the first, or one that renders from away from the map's eye, keeps the engine's
	 * bloom, logged once.
	 *
	 * @param InViewport   - Viewport the context belongs to
	 * @param InOutContext - Context to update
	 */
	void UpdateContext(const FDisplayClusterViewport& InViewport, FDisplayClusterViewport_Context& InOutContext);

	/**
	 * Game thread. Hands a view's bloom over from the engine once there is a map, and renders this node's own map once a
	 * frame when it needs one. Logs once when a view keeps the engine's bloom because it uses convolution bloom, or
	 * because a node set to receive the map has received none for a while. A path-traced view that leaves out a
	 * lighting component keeps the engine's bloom, as the map has every component.
	 */
	void SetupSceneView(const FDisplayClusterViewport& InViewport, const FDisplayClusterViewport_Context& InContext, FSceneView& InOutView);

	/** Render thread. Whether SetupSceneView handed the view's bloom over to this one. */
	static bool ShouldAddPass(const FDisplayClusterViewport_Context& InContext, const FSceneView& InView);

	/** Render thread. Adds this bloom to a view of the context. */
	FScreenPassTexture AddPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs, const FDisplayClusterViewport_Context& InContext);

	/** Render thread. Sets the map the views read, received from a map node or rendered here; nullptr to stop using one. */
	void SetMap_RenderThread(const TRefCountPtr<IPooledRenderTarget>& InMap);

	/** Game thread. Once a frame, after the views are set up: releases this node's own map when no view has read it for a while. */
	void FinalizeNewFrame();

	/** Game thread. Releases the map, its blurs and this node's capture. */
	void Release();

private:
	/** Whether a viewport context gets this bloom this frame. */
	static bool IsEnabled(const FDisplayClusterViewport_Context& InContext);

	/** Game thread. Whether this node renders its own map rather than receiving one over media. */
	bool ShouldRenderLocalMap() const;

	/** Game thread. Logs once when this node, set to receive the map, has received none for a while. */
	void LogMissingMap();

	/** Game thread. Renders this node's own map, once a frame. Returns whether this frame's map is queued ahead of the views. */
	bool UpdateLocalMap();

	/** Game thread. Destroys this node's capture and stops reading its map. */
	void ReleaseLocalMap();

private:
	const TSharedRef<FDisplayClusterViewportConfiguration, ESPMode::ThreadSafe> Configuration;

	/** This node's own map, when it needs one (game thread) */
	TSharedPtr<UE::DisplayCluster::Bloom::FMapRenderer, ESPMode::ThreadSafe> LocalMapRenderer;

	/** Root actor LocalMapRenderer is shared under (game thread) */
	TObjectKey<ADisplayClusterRootActor> LocalMapRootActor;

	/** Cluster node LocalMapRenderer was acquired for (game thread) */
	FString LocalMapClusterNodeId;

	/** GFrameCounter of the frame the local map was last rendered on (game thread) */
	uint64 LastLocalMapFrame = TNumericLimits<uint64>::Max();

	/** Whether the local map of frame LastLocalMapFrame was queued ahead of its views (game thread) */
	bool bLocalMapQueued = false;

	/** Whether a view's convolution bloom has been logged (game thread) */
	bool bConvolutionBloomLogged = false;

	/** Whether a viewport on another GPU has been logged (game thread) */
	bool bOtherGPULogged = false;

	/** Whether a viewport that renders from away from the map's eye has been logged (game thread) */
	bool bOtherEyeLogged = false;

	/** The map's eye this frame (game thread) */
	FVector MapEyeLocation = FVector::ZeroVector;

	/** Horizontal scale (projection M00) of the ViewPoint's frame this frame (game thread) */
	float MapLensProjectionM00 = 0.f;

	/** GFrameCounter of the frame the map's eye and frame were found on (game thread) */
	uint64 MapViewFrame = TNumericLimits<uint64>::Max();

	/** FPlatformTime::Seconds when a view first waited for a received map; negative before (game thread) */
	double MissingMapSinceSeconds = -1.0;

	/** Whether the missing map has been logged (game thread) */
	bool bMissingMapLogged = false;

	/** Whether the views have a map: written by the render thread, read by the game thread */
	std::atomic<bool> bHasMap{ false };

	/** The map the views read (render thread) */
	TRefCountPtr<IPooledRenderTarget> Map_RenderThread;

	/** The map's blurs, shared by every view (render thread) */
	FDisplayClusterShadersBloomState State_RenderThread;
};
