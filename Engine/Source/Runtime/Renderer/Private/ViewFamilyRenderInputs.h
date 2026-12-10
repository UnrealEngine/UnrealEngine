// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BatchedElements.h"
#include "MeshBatch.h"
#include "PostProcess/PostProcessRenderInputs.h"
#include "RendererInterface.h"
#include "SceneInterface.h"
#include "SceneRenderingAllocator.h"
#include "SceneView.h"

class FCustomRenderPassBase;
class FDynamicPrimitiveResource;
class FFXSystemInterface;
class FHitProxyConsumer;
class FScene;
class FSceneRenderer;
class FTexture2DResource;
class UTexture2D;

/** The elements a view's drawer drew on the game thread. Each scene renderer constructed from the inputs copies them into its FViewInfo. */
struct FRecordedViewElements
{
	FBatchedElements BatchedViewElements;
	FBatchedElements TopBatchedViewElements;
	TIndirectArray<FMeshBatch, SceneRenderingAllocator> ViewMeshElements;
	TIndirectArray<FMeshBatch, SceneRenderingAllocator> TopViewMeshElements;
	/** Owned by the inputs: initialized before the first renderer is constructed and released with the inputs. */
	TArray<FDynamicPrimitiveResource*> DynamicResources;
	bool bHasTranslucentViewMeshElements = false;
};

/** The game thread inputs of one view of a view family. */
struct FViewRenderInputs
{
	/** Copy of the caller's view, owned by the inputs and parented to the inputs' view family. */
	TUniquePtr<FSceneView> View;

	FRecordedViewElements Elements;

	/** Chosen when the inputs are created. Their resources are resolved when the builder executes, since a texture can replace its resource before then. */
	TWeakObjectPtr<UTexture2D> BloomConvolutionTexture;
	TWeakObjectPtr<UTexture2D> FilmGrainSourceTexture;

	const FTexture2DResource* FFTBloomKernelTexture = nullptr;
	const FTexture2DResource* FilmGrainTexture = nullptr;

	FPostProcessRenderInputs PostProcess;

	/** Created on the game thread, where custom culling implementations are registered. */
	TRefCountPtr<ICustomVisibilityQuery> CustomVisibilityQuery;

	bool bSceneCaptureMainViewJitter = false;
	bool bFogOnlyOnRenderedOpaque = false;
};

/** A custom render pass taken from the scene, with its view family and view built on the game thread like the main views. */
struct FCustomRenderPassRenderInputs
{
	FCustomRenderPassBase* CustomRenderPass = nullptr;

	/** Has no views; the render thread adds the pass's FViewInfo to its own copy. */
	TUniquePtr<FSceneViewFamily> ViewFamily;

	/** Parented to ViewFamily. */
	TUniquePtr<FSceneView> View;

	FPostProcessRenderInputs PostProcess;
};

/**
 * Everything a scene renderer is constructed from, captured once on the game thread. Created by ISceneRenderBuilder, which owns
 * it through a shared reference. Read only once captured, so any number of scene renderers can be constructed from it on the
 * render thread, except when it has custom render passes: the renderer takes ownership of those, so only one can be constructed.
 */
class FViewFamilyRenderInputs
{
public:
	FViewFamilyRenderInputs(FScene& InScene, const FSceneViewFamily& SourceViewFamily, FHitProxyConsumer* HitProxyConsumer);
	~FViewFamilyRenderInputs();

	UE_NONCOPYABLE(FViewFamilyRenderInputs);

	/**
	 * Captures the game thread state that must be current when the inputs render: the post-process settings resolved to render
	 * resources, texture resources and the FX system. Runs when the builder executes, so changes made after the inputs were
	 * created are picked up.
	 */
	void FinalizeCapture();

	/** Initializes the recorded dynamic primitive resources. Called before each renderer is constructed; only the first call does work. */
	void InitRenderResources_RenderThread();

	FScene& Scene;

	/** Copy of the caller's view family with its own forked plugin interfaces. Its views are the inputs' views. */
	FSceneViewFamily ViewFamily;

	TArray<FViewRenderInputs> Views;

	/** Custom render passes taken from the scene to render with this view family. */
	TArray<FCustomRenderPassRenderInputs> CustomRenderPasses;

	/** The scene's FX system when the inputs are finalized, unless world cleanup has marked it pending kill. */
	FFXSystemInterface* FXSystem = nullptr;

	/** Size of the view family's render target. A resize changes it on the game thread. */
	FIntPoint RenderTargetSize = FIntPoint::ZeroValue;

	bool bHasRequestedToggleFreeze = false;

	/** The inputs were created with a hit proxy consumer. */
	bool bHitTesting = false;

	/** Texture group sampler settings of the active device profile, which only the game thread can read. */
	ESamplerFilter WorldTextureGroupSamplerFilter = SF_Point;
	ESamplerFilter TerrainWeightmapTextureGroupSamplerFilter = SF_Point;
	int32 WorldTextureGroupMaxAnisotropy = 0;

	/** Linked inputs are constructed and rendered as one linked set of scene renderers. */
	FViewFamilyRenderInputs* LinkHead = nullptr;
	FViewFamilyRenderInputs* LinkNext = nullptr;

	/** The scene renderer the builder constructed from these inputs. Render thread only, set once the builder constructs its renderers. */
	FSceneRenderer* Renderer = nullptr;

private:
	void AddCustomRenderPass(const FSceneInterface::FCustomRenderPassRendererInput& PassInput);

	bool bRenderResourcesInitialized = false;
};
